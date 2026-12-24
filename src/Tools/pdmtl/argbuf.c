// argbuf.c - argument buffers: the resources a shader loads out of a buffer become parameters of their own
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "argbuf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <llvm-c/DebugInfo.h>
#include <llvm-c/Target.h>

#define MAX_ARGS 128
#define MAX_OPS 64
#define MAX_INFO 2048

struct flat {
  LLVMModuleRef mod;
  LLVMContextRef ctx;
  LLVMTargetDataRef td;
  LLVMValueRef fn, entry;
  // the descriptors of the entry's parameters, the added ones at the end
  LLVMValueRef args[MAX_ARGS];
  unsigned nargs, nparams;
  // Metal indices taken: buffers, textures, samplers
  uint64_t used[3];
  // the loads each new parameter replaces are found again by buffer and offset
  LLVMTypeRef ptype[PD_ARGREFS];
  LLVMValueRef load[256], info[MAX_INFO];
  int loadref[256];
  unsigned nload;
  struct pdmtl_argref *refs;
  unsigned nrefs;
};

static const char *md_str(LLVMValueRef v, unsigned *len) {
  *len = 0;
  return v && LLVMIsAMDString(v) ? LLVMGetMDString(v, len) : 0;
}

static int md_is(LLVMValueRef v, const char *s) {
  unsigned n;
  const char *p = md_str(v, &n);

  return p && n == strlen(s) && !memcmp(p, s, n);
}

static long md_int(LLVMValueRef v) {
  return v && LLVMIsAConstantInt(v) ? (long)LLVMConstIntGetZExtValue(v) : -1;
}

static int md_node(LLVMValueRef v, LLVMValueRef *ops, unsigned max) {
  int n;

  if (!v || !LLVMIsAMDNode(v) || (n = LLVMGetMDNodeNumOperands(v)) > (int)max)
    return -1;
  LLVMGetMDNodeOperands(v, ops);
  return n;
}

// the value after a tag in a descriptor
static int md_find(LLVMValueRef *ops, int n, const char *tag) {
  for (int i = 0; i < n - 1; i++) {
    if (md_is(ops[i], tag))
      return i + 1;
  }
  return -1;
}

// a descriptor's kind: PDMTL_ARG_BUFFER, _TEXTURE, _SAMPLER or -1
static int desc_kind(LLVMValueRef *ops, int n) {
  if (n < 2)
    return -1;
  if (md_is(ops[1], "air.buffer") || md_is(ops[1], "air.indirect_buffer"))
    return PDMTL_ARG_BUFFER;
  if (md_is(ops[1], "air.texture"))
    return PDMTL_ARG_TEXTURE;
  return md_is(ops[1], "air.sampler") ? PDMTL_ARG_SAMPLER : -1;
}

// one member of a struct_type_info node, at *at, which moves to the next
struct member {
  uint32_t off, size, count;
  LLVMValueRef type, desc;
};

static int next_member(LLVMValueRef *ops, int n, int *at, struct member *m) {
  int i = *at;

  if (i + 5 > n || md_int(ops[i]) < 0 || md_int(ops[i + 1]) < 0 || md_int(ops[i + 2]) < 0)
    return 0;
  m->off = (uint32_t)md_int(ops[i]), m->size = (uint32_t)md_int(ops[i + 1]), m->count = (uint32_t)md_int(ops[i + 2]);
  m->type = ops[i + 3], m->desc = 0;
  for (i += 5; i + 1 < n && ops[i] && LLVMIsAMDString(ops[i]); i += 2) {
    if (md_is(ops[i], "air.indirect_argument"))
      m->desc = ops[i + 1];
  }
  *at = i;
  return 1;
}

// the struct members of the buffer parameter an entry's descriptor describes
static int struct_info(LLVMValueRef desc, LLVMValueRef *out) {
  LLVMValueRef ops[MAX_OPS];
  int n = md_node(desc, ops, MAX_OPS), i;

  if (n < 0 || desc_kind(ops, n) != PDMTL_ARG_BUFFER || (i = md_find(ops, n, "air.struct_type_info")) < 0)
    return -1;
  return md_node(ops[i], out, MAX_INFO);
}

// a library's module can hold several entry points, name is the one wanted
static LLVMValueRef find_entry(LLVMModuleRef mod, const char *name, LLVMValueRef *fn, LLVMValueRef *args, int *nargs) {
  static const char *const lists[] = { "air.vertex", "air.fragment", "air.kernel" };
  LLVMValueRef nodes[64], ops[8];

  for (unsigned l = 0; l < 3; l++) {
    unsigned n = LLVMGetNamedMetadataNumOperands(mod, lists[l]);

    if (!n || n > 64)
      continue;
    LLVMGetNamedMetadataOperands(mod, lists[l], nodes);
    for (unsigned i = 0; i < n; i++) {
      size_t len;

      if (md_node(nodes[i], ops, 8) < 3 || !ops[0] || !LLVMIsAFunction(ops[0]) || strcmp(LLVMGetValueName2(ops[0], &len), name))
        continue;
      *fn = ops[0], *nargs = md_node(ops[2], args, MAX_ARGS - PD_ARGREFS);
      return *nargs < 0 ? 0 : nodes[i];
    }
  }
  return 0;
}

// p as a parameter of the entry and a constant byte offset: 1, 0 when it is something else, -1 when the offset
// is a run-time value
static int param_offset(struct flat *f, LLVMValueRef p, unsigned *param, uint64_t *off) {
  int dynamic = 0;

  *off = 0;
  for (;;) {
    if (LLVMIsAArgument(p)) {
      if (LLVMGetParamParent(p) != f->fn)
        return 0;
      for (*param = 0; LLVMGetParam(f->fn, *param) != p;)
        ++*param;
      return dynamic ? -1 : 1;
    }
    if (LLVMIsALoadInst(p)) {
      // a buffer this pass already found: a nested argument buffer
      for (unsigned i = 0; i < f->nload; i++) {
        if (f->load[i] == p && f->loadref[i] >= 0) {
          *param = f->nparams + (unsigned)f->loadref[i];
          return dynamic ? -1 : 1;
        }
      }
      return 0;
    }
    if (!LLVMIsAInstruction(p))
      return 0;

    LLVMOpcode op = LLVMGetInstructionOpcode(p);

    if (op == LLVMBitCast || op == LLVMAddrSpaceCast) {
      p = LLVMGetOperand(p, 0);
      continue;
    }
    if (op != LLVMGetElementPtr)
      return 0;

    LLVMTypeRef ty = LLVMGetGEPSourceElementType(p);

    for (int i = 1, n = LLVMGetNumOperands(p); i < n; i++) {
      LLVMValueRef ix = LLVMGetOperand(p, (unsigned)i);
      long long k = LLVMIsAConstantInt(ix) ? LLVMConstIntGetSExtValue(ix) : (dynamic = 1, 0);

      if (i > 1 && LLVMGetTypeKind(ty) == LLVMStructTypeKind) {
        *off += LLVMOffsetOfElement(f->td, ty, (unsigned)k);
        ty = LLVMStructGetTypeAtIndex(ty, (unsigned)k);
        continue;
      }
      if (i > 1)
        ty = LLVMGetElementType(ty);
      *off += (uint64_t)k * LLVMABISizeOfType(f->td, ty);
    }
    p = LLVMGetOperand(p, 0);
  }
}

// whether a branch or a condition chooses the pointer, and one of the choices is an entry parameter's or a nested buffer's
static int chosen(struct flat *f, LLVMValueRef p, LLVMValueRef *seen, unsigned *nseen, int joined) {
  LLVMOpcode op;

  if (LLVMIsAArgument(p))
    return joined && LLVMGetParamParent(p) == f->fn;
  if (LLVMIsALoadInst(p)) {
    for (unsigned i = 0; i < f->nload; i++) {
      if (f->load[i] == p)
        return joined;
    }
    return 0;
  }
  if (!LLVMIsAInstruction(p))
    return 0;
  op = LLVMGetInstructionOpcode(p);
  if (op == LLVMBitCast || op == LLVMAddrSpaceCast || op == LLVMGetElementPtr)
    return chosen(f, LLVMGetOperand(p, 0), seen, nseen, joined);
  if (op != LLVMPHI && op != LLVMSelect)
    return 0;
  for (unsigned i = 0; i < *nseen; i++) {
    if (seen[i] == p)
      return 0;
  }
  // too many to follow counts as one
  if (*nseen == 64)
    return 1;
  seen[(*nseen)++] = p;
  if (op == LLVMSelect)
    return chosen(f, LLVMGetOperand(p, 1), seen, nseen, 1) || chosen(f, LLVMGetOperand(p, 2), seen, nseen, 1);
  for (unsigned i = 0; i < LLVMCountIncoming(p); i++) {
    if (chosen(f, LLVMGetIncomingValue(p, i), seen, nseen, 1))
      return 1;
  }
  return 0;
}

static LLVMMetadataRef i32md(struct flat *f, unsigned v) {
  return LLVMValueAsMetadata(LLVMConstInt(LLVMInt32TypeInContext(f->ctx), v, 0));
}

// "array<texture2d<float, sample>, 4>" names one element of the array
static LLVMMetadataRef elem_name(struct flat *f, LLVMValueRef v) {
  unsigned n;
  const char *s = md_str(v, &n), *lt = s ? memchr(s, '<', n) : 0;
  int depth = 0;

  if (lt && n > 6 && (!memcmp(s, "array<", 6) || (n > 13 && !memcmp(s, "metal::array<", 13)))) {
    for (const char *p = ++lt; p < s + n; p++) {
      depth += *p == '<' ? 1 : *p == '>' ? -1 : 0;
      if (*p == ',' && !depth)
        return LLVMMDStringInContext2(f->ctx, lt, (size_t)(p - lt));
    }
  }
  return LLVMValueAsMetadata(v);
}

// the parameter a resource at off of parameter's struct becomes, made on first use, -1 with why
static int ref_for(struct flat *f, unsigned param, uint64_t off, LLVMTypeRef pt, const char **why) {
  LLVMValueRef *info = f->info, ops[MAX_OPS], pops[MAX_OPS];
  LLVMMetadataRef out[MAX_OPS];
  struct member m;
  int n, at = 0, kind, loc, ploc, pn;
  unsigned slot = 0;

  if (param >= f->nargs || (pn = md_node(f->args[param], pops, MAX_OPS)) < 0 ||
      (ploc = md_find(pops, pn, "air.location_index")) < 0)
    return *why = "comes from a parameter with no buffer index", -1;

  unsigned buffer = (unsigned)md_int(pops[ploc]);

  if (buffer > 30)
    return *why = "comes from a buffer index above 30", -1;
  for (unsigned i = 0; i < f->nrefs; i++) {
    if (f->refs[i].buffer == buffer && f->refs[i].off == off)
      return (int)i;
  }

  n = struct_info(f->args[param], info);
  while (n > 0 && next_member(info, n, &at, &m)) {
    if (off < m.off || off >= m.off + (uint64_t)m.size * (m.count ? m.count : 1) || (off - m.off) % m.size || !m.desc)
      continue;
    if ((n = md_node(m.desc, ops, MAX_OPS)) < 0 || (kind = desc_kind(ops, n)) < 0 ||
        (loc = md_find(ops, n, "air.location_index")) < 0)
      break;
    if (f->nrefs == PD_ARGREFS || f->nargs == MAX_ARGS)
      return *why = "is one too many", -1;

    // the lowest index that the shader and the caller leave free
    while (slot < (kind == PDMTL_ARG_BUFFER ? 31u : 16u) && f->used[kind] >> slot & 1)
      slot++;
    if (slot == (kind == PDMTL_ARG_BUFFER ? 31u : 16u))
      return *why = "finds no free index", -1;
    f->used[kind] |= 1ull << slot;

    for (int i = 0; i < n; i++)
      out[i] = ops[i] ? LLVMValueAsMetadata(ops[i]) : 0;
    out[0] = i32md(f, f->nargs), out[loc] = i32md(f, slot);
    if (loc + 1 < n && md_int(ops[loc + 1]) >= 0)
      out[loc + 1] = i32md(f, 1);
    if ((at = md_find(ops, n, "air.arg_type_name")) > 0)
      out[at] = elem_name(f, ops[at]);
    f->args[f->nargs++] = LLVMMetadataAsValue(f->ctx, LLVMMDNodeInContext2(f->ctx, out, (size_t)n));

    struct pdmtl_argref *r = &f->refs[f->nrefs];

    r->kind = (uint8_t)kind, r->buffer = (uint8_t)buffer, r->slot = (uint8_t)slot, r->off = (uint32_t)off;
    f->ptype[f->nrefs] = pt;
    return (int)f->nrefs++;
  }
  return *why = "is not described by the shader's metadata", -1;
}

// a new entry function with the extra parameters takes over the old one's body, name and metadata
static void rebuild(struct flat *f) {
  LLVMTypeRef ft = LLVMGlobalGetValueType(f->fn), pt[MAX_ARGS];
  LLVMMetadataRef md[MAX_ARGS], sp = LLVMGetSubprogram(f->fn);
  LLVMBasicBlockRef b;
  LLVMValueRef g;
  size_t nl;
  char name[256];

  LLVMGetParamTypes(ft, pt);
  for (unsigned i = 0; i < f->nrefs; i++)
    pt[f->nparams + i] = f->ptype[i];
  snprintf(name, sizeof(name), "%s", LLVMGetValueName2(f->fn, &nl));
  LLVMSetValueName2(f->fn, "", 0);
  g = LLVMAddFunction(f->mod, name, LLVMFunctionType(LLVMGetReturnType(ft), pt, f->nparams + f->nrefs, 0));

  while ((b = LLVMGetFirstBasicBlock(f->fn))) {
    LLVMRemoveBasicBlockFromParent(b);
    LLVMAppendExistingBasicBlock(g, b);
  }
  for (unsigned i = 0; i < f->nparams; i++)
    LLVMReplaceAllUsesWith(LLVMGetParam(f->fn, i), LLVMGetParam(g, i));
  for (unsigned i = 0; i < f->nload; i++) {
    if (f->loadref[i] < 0)
      continue;
    LLVMReplaceAllUsesWith(f->load[i], LLVMGetParam(g, f->nparams + (unsigned)f->loadref[i]));
    LLVMInstructionEraseFromParent(f->load[i]);
  }
  if (sp)
    LLVMSetSubprogram(f->fn, 0), LLVMSetSubprogram(g, sp);
  LLVMReplaceAllUsesWith(f->fn, g);
  LLVMDeleteFunction(f->fn);
  f->fn = g;

  for (unsigned i = 0; i < f->nargs; i++)
    md[i] = LLVMValueAsMetadata(f->args[i]);
  LLVMReplaceMDNodeOperandWith(f->entry, 2, LLVMMDNodeInContext2(f->ctx, md, f->nargs));
}

int pd_argbuf_flatten(LLVMModuleRef mod, const char *name, uint32_t taken, struct pdmtl_argref *refs, char *err,
                      size_t errlen) {
  struct flat *f = calloc(1, sizeof(*f));
  LLVMValueRef ops[MAX_OPS];
  int n, rc = 0, more = 1;

  f->mod = mod, f->ctx = LLVMGetModuleContext(mod), f->refs = refs, f->used[PDMTL_ARG_BUFFER] = taken;
  f->td = LLVMCreateTargetData(LLVMGetDataLayoutStr(mod));
  if (!(f->entry = find_entry(mod, name, &f->fn, f->args, &n)))
    goto done;
  f->nargs = (unsigned)n, f->nparams = LLVMCountParams(f->fn);
  if (f->nargs != f->nparams || f->nparams + PD_ARGREFS > MAX_ARGS)
    goto done;

  for (unsigned i = 0; i < f->nargs; i++) {
    int k, loc, dn = md_node(f->args[i], ops, MAX_OPS);

    if (dn < 0 || (k = desc_kind(ops, dn)) < 0 || (loc = md_find(ops, dn, "air.location_index")) < 0)
      continue;
    long at = md_int(ops[loc]), cnt = loc + 1 < dn ? md_int(ops[loc + 1]) : 1;

    for (long j = 0; j < (cnt < 1 ? 1 : cnt) && at >= 0 && at + j < 64; j++)
      f->used[k] |= 1ull << (at + j);
  }

  // a pointer found in one round may itself lead to another argument buffer
  while (more) {
    more = 0;
    for (LLVMBasicBlockRef b = LLVMGetFirstBasicBlock(f->fn); b; b = LLVMGetNextBasicBlock(b)) {
      for (LLVMValueRef i = LLVMGetFirstInstruction(b); i; i = LLVMGetNextInstruction(i)) {
        LLVMValueRef seen[64];
        const char *why = 0;
        unsigned param, k, nseen = 0;
        uint64_t off;
        int r;

        if (!LLVMIsALoadInst(i) || LLVMGetTypeKind(LLVMTypeOf(i)) != LLVMPointerTypeKind)
          continue;
        for (k = 0; k < f->nload && f->load[k] != i; k++)
          ;
        if (k < f->nload)
          continue;
        if (!(r = param_offset(f, LLVMGetOperand(i, 0), &param, &off))) {
          if (!chosen(f, LLVMGetOperand(i, 0), seen, &nseen, 0))
            continue;
          snprintf(err, errlen, "a resource in an argument buffer is chosen at run time");
          rc = -1;
          goto done;
        }
        r = r < 0 ? (why = "is indexed by a run-time value", -1) : ref_for(f, param, off, LLVMTypeOf(i), &why);
        if (r < 0 || f->nload == 256) {
          snprintf(err, errlen, "a resource in an argument buffer %s", why ? why : "is loaded too often");
          rc = -1;
          goto done;
        }
        f->load[f->nload] = i, f->loadref[f->nload++] = r, more = 1;
      }
    }
  }

  if (f->nrefs)
    rebuild(f);
  rc = (int)f->nrefs;
done:
  LLVMDisposeTargetData(f->td);
  free(f);
  return rc;
}

unsigned pd_argbuf_members(LLVMModuleRef mod, const char *name, unsigned buffer, struct pdmtl_argmember *out,
                           unsigned max, uint32_t *size, uint32_t *align) {
  LLVMValueRef *info = calloc(MAX_INFO, sizeof(*info)), fn, args[MAX_ARGS], ops[MAX_OPS];
  int nargs, n, at;
  unsigned cnt = 0;

  *size = *align = 0;
  if (!find_entry(mod, name, &fn, args, &nargs))
    nargs = 0;
  for (int i = 0; i < nargs; i++) {
    struct member m;
    long next = 0;
    int dn = md_node(args[i], ops, MAX_OPS), t;

    if (dn < 0 || desc_kind(ops, dn) != PDMTL_ARG_BUFFER || (at = md_find(ops, dn, "air.location_index")) < 0 ||
        md_int(ops[at]) != (long)buffer)
      continue;
    if ((t = md_find(ops, dn, "air.arg_type_size")) > 0)
      *size = (uint32_t)md_int(ops[t]);
    if ((t = md_find(ops, dn, "air.arg_type_align_size")) > 0)
      *align = (uint32_t)md_int(ops[t]);
    n = struct_info(args[i], info), at = 0;
    while (n > 0 && cnt < max && next_member(info, n, &at, &m)) {
      struct pdmtl_argmember *o = &out[cnt++];
      LLVMValueRef mo[MAX_OPS];
      int mn = m.desc ? md_node(m.desc, mo, MAX_OPS) : -1, loc = mn > 0 ? md_find(mo, mn, "air.location_index") : -1;

      o->kind = mn > 0 ? desc_kind(mo, mn) : -1;
      if (o->kind < 0)
        o->kind = PDMTL_ARG_CONSTANT;
      // a member without an id follows the one before it
      o->index = (uint32_t)(loc > 0 ? md_int(mo[loc]) : next);
      o->off = m.off, o->size = m.size, o->count = m.count;
      next = (long)o->index + (m.count ? m.count : 1);
    }
    break;
  }
  free(info);
  return cnt;
}
