// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// indium-pd: argument buffers. An encoder writes 8 bytes per resource, laid out as the shader's own struct, and a
// draw or dispatch binds what those bytes name to the parameters pdmtl_fn_flatten gave the shader
#include "pd.hpp"

#include <indium/pd-arguments.hpp>

#include <cstdio>
#include <cstring>

namespace IndiumPD {
	// texture and sampler words carry a tag above any arena offset, 0 is a nil resource
	static constexpr uint64_t textureTag = 1ull << 62, samplerTag = 1ull << 61;

	// what the encoders have named, the owner keeps the resources alive as Metal asks of it
	static struct {
		std::mutex mu;
		std::map<uint32_t, std::vector<std::weak_ptr<Buffer>>> buffers;
		std::map<uint64_t, std::weak_ptr<Texture>> textures;
		uint64_t next = 1;
	} named;

	uint64_t argumentWord(std::shared_ptr<Indium::Buffer> buffer, size_t offset) {
		auto b = std::dynamic_pointer_cast<Buffer>(buffer);

		if (!b)
			return 0;
		std::lock_guard<std::mutex> lock(named.mu);
		auto &at = named.buffers[b->offset()];
		bool known = false;
		for (size_t i = 0; i < at.size();) {
			auto o = at[i].lock();
			if (!o) {
				at.erase(at.begin() + (long)i);
				continue;
			}
			known |= o == b, i++;
		}
		if (!known)
			at.push_back(b);
		return (uint64_t)b->offset() + offset;
	}

	uint64_t argumentWord(std::shared_ptr<Indium::Texture> texture) {
		auto t = std::dynamic_pointer_cast<Texture>(texture);

		if (!t)
			return 0;
		std::lock_guard<std::mutex> lock(named.mu);
		if (!t->argumentId) {
			t->argumentId = named.next++;
			if (named.next % 1024 == 0) {
				for (auto i = named.textures.begin(); i != named.textures.end();)
					i = i->second.expired() ? named.textures.erase(i) : std::next(i);
			}
		}
		named.textures[t->argumentId] = t;
		return textureTag | t->argumentId;
	}

	uint64_t argumentWord(std::shared_ptr<Indium::SamplerState> sampler) {
		auto s = std::dynamic_pointer_cast<SamplerState>(sampler);

		return s ? samplerTag | s->flags() : 0;
	}

	static std::shared_ptr<Buffer> bufferAt(uint64_t word) {
		std::lock_guard<std::mutex> lock(named.mu);

		for (auto i = named.buffers.upper_bound((uint32_t)word); i != named.buffers.begin();) {
			--i;
			for (auto &w: i->second) {
				auto b = w.lock();
				if (b && word < (uint64_t)b->offset() + b->length())
					return b;
			}
		}
		return nullptr;
	}

	static std::shared_ptr<Texture> textureAt(uint64_t word) {
		std::lock_guard<std::mutex> lock(named.mu);
		auto i = named.textures.find(word & ~textureTag);

		return i == named.textures.end() ? nullptr : i->second.lock();
	}

	bool bindArguments(struct pdmtl_fn *fn, const ArgumentSlots &to, std::vector<std::shared_ptr<void>> &keep) {
		const struct pdmtl_argref *r;
		int n = pdmtl_fn_argrefs(fn, &r);

		for (int i = 0; i < n; i++, r++) {
			if (r->buffer >= PD_METAL_BUFS || r->slot >= (r->kind == PDMTL_ARG_BUFFER ? PD_METAL_BUFS : PD_DRAW_TEXS)) {
				fprintf(stderr, "indium-pd: an argument buffer's resource has no valid index\n");
				return false;
			}
			struct PDDrawBuffer *from = r->buffer < to.lowBuffers ? &to.buffers[r->buffer] : &to.highBuffers[r->buffer - to.lowBuffers];
			uint64_t word = 0;

			if (from->size >= 8 && r->off <= from->size - 8)
				memcpy(&word, pdmtl_arena() + from->off + r->off, 8);
			if (r->kind == PDMTL_ARG_SAMPLER) {
				to.samplers[r->slot] = (uint32_t)word;
			} else if (r->kind == PDMTL_ARG_TEXTURE) {
				auto t = textureAt(word);
				memset(&to.textures[r->slot], 0, sizeof(*to.textures));
				if (!t)
					continue;
				t->pullSurface();
				if (t->describe(&to.textures[r->slot]))
					t->layout(&to.layouts[r->slot]);
				keep.push_back(t);
			} else {
				struct PDDrawBuffer *b = r->slot < to.lowBuffers ? &to.buffers[r->slot] : &to.highBuffers[r->slot - to.lowBuffers];
				auto o = word ? bufferAt(word) : nullptr;
				if (b->size && r->slot < PD_VERTEX_ATTRS && to.vertexLayouts && to.vertexLayouts[r->slot].stride) {
					fprintf(stderr, "indium-pd: buffer %u is a vertex buffer and an argument buffer's resource\n", r->slot);
					return false;
				}
				memset(b, 0, sizeof(*b));
				if (!o)
					continue;
				b->id = r->slot + 1u, b->off = (uint32_t)word, b->size = (uint32_t)(o->offset() + o->length() - word);
				keep.push_back(o);
			}
		}
		return n >= 0;
	}

	std::vector<ArgumentMember> argumentMembers(std::shared_ptr<Indium::Function> function, size_t buffer, size_t &size, size_t &align) {
		auto f = std::dynamic_pointer_cast<Function>(function);
		struct pdmtl_argmember m[256];
		std::vector<ArgumentMember> out;
		uint32_t s = 0, a = 0;

		if (f) {
			unsigned n = pdmtl_fn_argmembers(f->fn(), (unsigned)buffer, m, 256, &s, &a);
			for (unsigned i = 0; i < n; i++)
				out.push_back({ (ArgumentKind)m[i].kind, m[i].index, m[i].off, m[i].size, m[i].count });
		}
		size = s, align = a;
		return out;
	}
};
