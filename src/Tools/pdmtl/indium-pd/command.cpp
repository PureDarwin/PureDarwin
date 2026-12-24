// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// indium-pd: command queues, buffers and encoders. Encoders keep Metal's bound state and snapshot it
// into a PD request per draw or dispatch, which runs on the device's thread at commit
#include "pd.hpp"

#include <indium/pd-sync.hpp>
#include <indium/pd-tile.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>

extern "C" {
#include "vulkan/vk.h"
}

namespace IndiumPD {
	static std::shared_ptr<Buffer> asBuffer(const std::shared_ptr<Indium::Buffer> &b) {
		return std::dynamic_pointer_cast<Buffer>(b);
	}

	static std::shared_ptr<Texture> asTexture(const std::shared_ptr<Indium::Texture> &t) {
		return std::dynamic_pointer_cast<Texture>(t);
	}

	// the region has to lie inside both levels, false when the copy has to be done in memory
	static bool copyOnGPU(const Texture &s, size_t sslice, size_t slevel, Indium::Origin so, const Texture &d, size_t dslice, size_t dlevel,
	                      Indium::Origin dorg, size_t w, size_t h) {
		struct PDTexRegion from = {}, to = {};

		if (!w || !h || !s.describe(&from.t) || !d.describe(&to.t))
			return false;
		s.layout(&from.l), d.layout(&to.l);
		from.level = (uint32_t)slevel, from.slice = (uint32_t)sslice, from.x = (uint32_t)so.x, from.y = (uint32_t)so.y;
		to.level = (uint32_t)dlevel, to.slice = (uint32_t)dslice, to.x = (uint32_t)dorg.x, to.y = (uint32_t)dorg.y;
		return pdmtl_copy_texture(&from, &to, (uint32_t)w, (uint32_t)h);
	}

	static void report(const char *what, int rc) {
		static int told;

		if (rc && told++ < 8)
			fprintf(stderr, "indium-pd: %s failed: %d\n", what, rc);
	}

	// INDIUM_PD_TRACE=1: one line per job
	static bool trace() {
		static int on = -1;

		if (on < 0)
			on = getenv("INDIUM_PD_TRACE") != nullptr;
		return on;
	}

	uint64_t nowUs() {
		struct timespec ts;

		clock_gettime(CLOCK_MONOTONIC, &ts);
		return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
	}

	bool profiling() {
		static int on = -1;

		if (on < 0)
			on = getenv("INDIUM_PD_PROFILE") != nullptr;
		return on;
	}

	// sums since the last line, all in microseconds
	static struct {
		std::mutex mu;
		uint64_t start, jobs_us, idle, acquire, present, finish, vk, gl, cpu, frames;
		struct pd_vk_stats s;
	} prof;

	void profileJob(uint64_t us, bool vulkan) {
		std::lock_guard<std::mutex> lock(prof.mu);
		auto &s = prof.s;
		const auto &l = pd_vk_last;

		prof.jobs_us += us;
		(vulkan ? prof.vk : pdmtl_last_on_opengl() ? prof.gl : prof.cpu)++;
		if (!vulkan)
			return;
		s.translate += l.translate, s.pipeline += l.pipeline, s.upload += l.upload, s.run += l.run, s.readback += l.readback;
		s.barrier_us += l.barrier_us, s.barriers += l.barriers;
		s.binds_skipped += l.binds_skipped;
		s.buffer_us += l.buffer_us, s.drawcmd_us += l.drawcmd_us;
		s.buffer_scan_us += l.buffer_scan_us, s.buffer_hash_us += l.buffer_hash_us, s.buffer_hash_bytes += l.buffer_hash_bytes;
		s.buffer_sync_us += l.buffer_sync_us, s.buffer_copy_us += l.buffer_copy_us;
		s.buffer_watch_us += l.buffer_watch_us, s.buffer_watch_checks += l.buffer_watch_checks;
		s.buffer_watch_fast += l.buffer_watch_fast, s.buffer_watch_pages += l.buffer_watch_pages;
		s.image_copy_us += l.image_copy_us, s.image_copy_bytes += l.image_copy_bytes;
		s.image_create_us += l.image_create_us, s.image_creates += l.image_creates;
		s.attachment_us += l.attachment_us, s.bind_us += l.bind_us;
		s.range_hash_calls += l.range_hash_calls, s.range_hash_hits += l.range_hash_hits;
		s.range_hash_misses += l.range_hash_misses, s.range_hash_collisions += l.range_hash_collisions;
		s.range_hash_stale += l.range_hash_stale, s.range_hash_bytes += l.range_hash_bytes;
		s.buffer_overlap_us += l.buffer_overlap_us, s.res_slot_us += l.res_slot_us;
		s.res_overlap_us += l.res_overlap_us, s.res_lru_us += l.res_lru_us;
		s.wait += l.wait, s.up_bytes += l.up_bytes, s.down_bytes += l.down_bytes, s.teardown += l.teardown;
		s.submits += l.submits, s.allocs += l.allocs, s.pipeline_cached += l.pipeline_cached;
	}

	void profileAcquire(uint64_t idleUs, uint64_t acquireUs) {
		std::lock_guard<std::mutex> lock(prof.mu);

		prof.idle += idleUs, prof.acquire += acquireUs;
	}

	void profilePresent(uint64_t us) {
		std::lock_guard<std::mutex> lock(prof.mu);
		uint64_t t = nowUs();

		prof.present += us, prof.frames++;
		if (!prof.start)
			prof.start = t;
		if (t - prof.start < 1000000)
			return;
		double sec = (t - prof.start) / 1e6, f = prof.frames ? (double)prof.frames : 1;
		auto &s = prof.s;
		fprintf(stderr,
		        "indium-pd: %.1f fps, per frame ms: jobs %.2f (%llu vk %llu gl %llu cpu) [translate %.2f pipeline %.2f upload %.2f run %.2f "
		        "readback %.2f teardown %.2f; buffers %.2f (scan %.2f hash %.2f/%.2fMB overlap %.2f watch %.2f %llu/%llu fast %llu pages sync %.2f copy %.2f; slot %.2f overlap %.2f LRU %.2f) drawcmd %.2f, barriers %.2f ms/%llu, %llu binds skipped, waits %.2f in %.1f submits, %.1f allocs, %.2f MB up %.2f MB back, %.1f pipelines cached] "
		        "idle-wait %.2f acquire %.2f present %.2f finish %.2f\n",
		        prof.frames / sec, prof.jobs_us / f / 1e3, (unsigned long long)prof.vk, (unsigned long long)prof.gl, (unsigned long long)prof.cpu, s.translate / f / 1e3,
		        s.pipeline / f / 1e3, s.upload / f / 1e3, s.run / f / 1e3, s.readback / f / 1e3, s.teardown / f / 1e3,
		        s.buffer_us / f / 1e3, s.buffer_scan_us / f / 1e3, s.buffer_hash_us / f / 1e3, s.buffer_hash_bytes / f / 1e6,
		        s.buffer_overlap_us / f / 1e3, s.buffer_watch_us / f / 1e3,
		        (unsigned long long)(s.buffer_watch_fast / f), (unsigned long long)(s.buffer_watch_checks / f),
		        (unsigned long long)(s.buffer_watch_pages / f), s.buffer_sync_us / f / 1e3, s.buffer_copy_us / f / 1e3,
		        s.res_slot_us / f / 1e3, s.res_overlap_us / f / 1e3, s.res_lru_us / f / 1e3,
		        s.drawcmd_us / f / 1e3, s.barrier_us / f / 1e3,
		        (unsigned long long)(s.barriers / f), (unsigned long long)(s.binds_skipped / f), s.wait / f / 1e3,
		        s.submits / f, s.allocs / f, s.up_bytes / f / 1e6, s.down_bytes / f / 1e6, s.pipeline_cached / f, prof.idle / f / 1e3,
		        prof.acquire / f / 1e3, prof.present / f / 1e3, prof.finish / f / 1e3);
		fprintf(stderr, "indium-pd: upload detail per frame ms: attachments %.2f bind %.2f image-create %.2f (%llu) image-copy %.2f ms / %.2f MB\n",
		        s.attachment_us / f / 1e3, s.bind_us / f / 1e3, s.image_create_us / f / 1e3,
		        (unsigned long long)(s.image_creates / f), s.image_copy_us / f / 1e3, s.image_copy_bytes / f / 1e6);
		fprintf(stderr, "indium-pd: range hashes per frame: %llu calls %llu hits %llu misses %llu collisions %llu stale / %.2f MB hashed\n",
		        (unsigned long long)(s.range_hash_calls / f), (unsigned long long)(s.range_hash_hits / f),
		        (unsigned long long)(s.range_hash_misses / f), (unsigned long long)(s.range_hash_collisions / f),
		        (unsigned long long)(s.range_hash_stale / f), s.range_hash_bytes / f / 1e6);
		prof.jobs_us = prof.idle = prof.acquire = prof.present = prof.finish = prof.vk = prof.gl = prof.cpu = prof.frames = 0;
		memset(&prof.s, 0, sizeof(prof.s));
		prof.start = t;
	}

	static void profileFinish(uint64_t us) {
		if (!profiling())
			return;
		std::lock_guard<std::mutex> lock(prof.mu);
		prof.finish += us;
	}

	void runDraw(struct PDDrawRequest &r) {
		uint64_t t0 = profiling() ? nowUs() : 0;
		int rc = pdmtl_exec_draw(&r);

		if (t0)
			profileJob(nowUs() - t0, pdmtl_last_on_vulkan());

		if (trace())
			fprintf(stderr, "indium-pd: draw prim %u count %u%s inst %u target %ux%u fmt %u vp %g,%g %gx%g -> %d (%s)\n", r.prim, r.count,
			        r.indexed ? " indexed" : "", r.instances, r.tw, r.th, r.tfmt, r.viewport[0], r.viewport[1], r.viewport[2], r.viewport[3], rc,
			        pdmtl_last_on_opengl() ? "opengl" : pdmtl_last_on_vulkan() ? "vulkan" : "cpu");
		report("draw", rc);
	}

	// an indirect draw's arguments (MTLDraw[Indexed]PrimitivesIndirectArguments) as the GPU left them when the draw
	// runs, false when they draw nothing
	static bool indirectDraw(struct PDDrawRequest &r, uint32_t off) {
		const uint32_t *a;

		pdmtl_sync(off, 20);
		a = (const uint32_t *)(pdmtl_arena() + off);
		if (!a[0] || !a[1])
			return false;
		r.count = a[0], r.instances = a[1];
		if (r.indexed) {
			r.indexOff += a[2] * r.indexBytes;
			r.ext.baseVertex = (int32_t)a[3], r.ext.baseInstance = a[4];
		} else {
			r.ext.firstVertex = a[2], r.ext.baseInstance = a[3];
		}
		return true;
	}

	// an indirect dispatch's threadgroupsPerGrid (MTLDispatchThreadgroupsIndirectArguments) when it runs
	static bool indirectDispatch(struct PDComputeRequest &r, uint32_t off) {
		const uint32_t *a;

		pdmtl_sync(off, 12);
		a = (const uint32_t *)(pdmtl_arena() + off);
		if (!a[0] || !a[1] || !a[2])
			return false;
		r.grid[0] = a[0], r.grid[1] = a[1], r.grid[2] = a[2];
		return true;
	}

	void runCompute(struct PDComputeRequest &r) {
		uint64_t t0 = profiling() ? nowUs() : 0;
		int rc = pdmtl_exec_compute(&r);

		if (t0)
			profileJob(nowUs() - t0, pdmtl_last_on_vulkan());
		report("dispatch", rc);
	}

	void runTile(struct PDTileRequest &r) {
		uint64_t t0 = profiling() ? nowUs() : 0;
		int rc = pdmtl_exec_tile(&r);

		if (t0)
			profileJob(nowUs() - t0, pdmtl_last_on_vulkan());
		report("tile dispatch", rc);
	}

	// bound buffers: arena offset and length, or bytes copied into the scratch ring
	struct Binding {
		std::shared_ptr<Buffer> buffer;
		uint32_t off = 0, size = 0;
		// the attributeStride a bind gave, for layouts whose stride is MTLBufferLayoutStrideDynamic
		uint32_t stride = 0;
	};

	static void bindBuffer(Binding *slots, size_t n, std::shared_ptr<Indium::Buffer> buffer, size_t offset, size_t index) {
		if (index >= n)
			return;
		auto b = asBuffer(buffer);
		slots[index].buffer = b;
		slots[index].stride = 0;
		slots[index].off = b ? b->offset() + (uint32_t)offset : 0;
		slots[index].size = b ? (uint32_t)(b->length() - offset) : 0;
	}

	static void bindBytes(Binding *slots, size_t n, const void *bytes, size_t length, size_t index) {
		if (index >= n)
			return;
		slots[index].buffer = nullptr;
		slots[index].stride = 0;
		slots[index].off = heap.scratch(bytes, length);
		slots[index].size = (uint32_t)length;
	}

	static void setOffset(Binding *slots, size_t n, size_t offset, size_t index) {
		if (index >= n || !slots[index].buffer)
			return;
		slots[index].off = slots[index].buffer->offset() + (uint32_t)offset;
		slots[index].size = (uint32_t)(slots[index].buffer->length() - offset);
	}

	// metal leaves a buffer the shader reads but the encoder never bound undefined, here it reads 64 KB of zeros,
	// so a draw that forgets one (Apple's OpenGL-to-Metal sample, its reflection pass) still runs
	static void fillBuffers(CommandBuffer &cb, struct PDDrawBuffer *out, const Binding *slots, size_t n, size_t first = 0) {
		for (size_t i = 0; i < n; i++) {
			const Binding &binding = slots[first + i];
			if (!binding.size)
				continue;
			cb.keepResource(binding.buffer);
			out[i].id = (uint32_t)(first + i) + 1, out[i].off = binding.off, out[i].size = binding.size;
		}
	}

	// a pass's visibility results by arena offset, made when its jobs run
	struct Visibility {
		std::map<uint32_t, uint32_t> ids;
	};

	class RenderEncoder: public Indium::RenderCommandEncoder {
	public:
		RenderEncoder(std::shared_ptr<CommandBuffer> cb, const Indium::RenderPassDescriptor &pass): _cb(cb), _pass(pass) {
			auto &c = pass.colorAttachments;
			for (size_t i = 0; i < c.size() && i < PD_DRAW_RTS; i++) {
				auto t = asTexture(c[i].texture);
				// a pass that only clears a surface still changes it
				cb->noteSurfaceWrite(t);
				if (!t || c[i].loadAction != Indium::LoadAction::Clear)
					continue;
				Indium::ClearColor col = c[i].clearColor;
				cb->add([t, col] { clear(t, col); });
			}
			if (!c.empty() && c[0].texture) {
				_viewport = { 0, 0, (double)c[0].texture->width(), (double)c[0].texture->height(), 0, 1 };
			}
			// the depth and stencil attachments are one texture here: the depth one, else the stencil one
			if (pass.depthAttachment && pass.depthAttachment->texture)
				_depth = asTexture(pass.depthAttachment->texture);
			else if (pass.stencilAttachment && pass.stencilAttachment->texture)
				_depth = asTexture(pass.stencilAttachment->texture);
			// without a colour attachment the depth texture gives the default viewport
			if ((c.empty() || !c[0].texture) && _depth)
				_viewport = { 0, 0, (double)_depth->width(), (double)_depth->height(), 0, 1 };
			{
				int which = (pass.depthAttachment && pass.depthAttachment->loadAction == Indium::LoadAction::Clear ? PDMTL_CLEAR_DEPTH : 0) |
				            (pass.stencilAttachment && pass.stencilAttachment->loadAction == Indium::LoadAction::Clear ? PDMTL_CLEAR_STENCIL : 0);
				float d = pass.depthAttachment ? (float)pass.depthAttachment->clearDepth : 1.0f;
				unsigned s = pass.stencilAttachment ? pass.stencilAttachment->clearStencil : 0;
				auto z = _depth;
				struct PDDrawTex zt;

				if (z && which && z->describe(&zt))
					cb->add([zt, d, s, which] { pdmtl_fill_depth(&zt, d, s, which); });
			}
		}

		// a resolving attachment's single sample goes to its resolve texture once the pass's draws have run
		void endEncoding() override {
			auto &c = _pass.colorAttachments;
			auto cb = _cb.lock();
			if (!cb)
				return;
			if (_vis)
				cb->add([vis = _vis] {
					for (auto &r: vis->ids)
						pdmtl_visibility_end(r.second);
				});
			for (size_t i = 0; i < c.size(); i++) {
				auto act = c[i].storeAction;
				if (act != Indium::StoreAction::MultisampleResolve && act != Indium::StoreAction::StoreAndMultisampleResolve)
					continue;
				auto s = asTexture(c[i].texture), d = asTexture(c[i].resolveTexture);
				size_t level = c[i].resolveLevel, slice = c[i].resolveSlice;
				if (!s || !d || s == d || formatBytes(s->pixelFormat()) != formatBytes(d->pixelFormat()) || level >= d->levels())
					continue;
				cb->noteSurfaceWrite(d);
				cb->add([s, d, level, slice] {
					size_t bpp = formatBytes(s->pixelFormat());
					size_t w = std::min(s->width(), std::max<size_t>(d->width() >> level, 1));
					size_t h = std::min(s->height(), std::max<size_t>(d->height() >> level, 1));
					s->pullSurface();
					d->pullSurface();
					if (copyOnGPU(*s, 0, 0, { 0, 0, 0 }, *d, slice, level, { 0, 0, 0 }, w, h))
						return;
					pdmtl_sync(s->offset(), s->totalBytes());
					pdmtl_sync(d->offset(), d->totalBytes());
					for (size_t y = 0; y < h; y++)
						memcpy(d->levelBytes(level, slice) + y * d->levelBytesPerRow(level), s->levelBytes(0, 0) + y * s->levelBytesPerRow(0), w * bpp);
					pdmtl_dirty(d->offset(), d->totalBytes());
				});
			}
		}

		// metal's deferred store action: the one given at the pass's end replaces the descriptor's
		void setStoreAction(int attachment, Indium::StoreAction action) {
			if (attachment >= 0 && (size_t)attachment < _pass.colorAttachments.size())
				_pass.colorAttachments[attachment].storeAction = action;
			else if (attachment == storeDepth && _pass.depthAttachment)
				_pass.depthAttachment->storeAction = action;
			else if (attachment == storeStencil && _pass.stencilAttachment)
				_pass.stencilAttachment->storeAction = action;
		}

		void setRenderPipelineState(std::shared_ptr<Indium::RenderPipelineState> s) override {
			_pipeline = std::dynamic_pointer_cast<RenderPipelineState>(s);
		}
		void setFrontFacingWinding(Indium::Winding w) override { _ccw = w == Indium::Winding::CounterClockwise; }
		void setCullMode(Indium::CullMode m) override { _cull = (uint32_t)m & 3; }
		void setDepthBias(float bias, float slope, float clamp) override { _bias[0] = bias, _bias[1] = slope, _bias[2] = clamp; }
		void setDepthClipMode(Indium::DepthClipMode m) override { _clamp = m == Indium::DepthClipMode::Clamp; }
		void setViewport(const Indium::Viewport &v) override { _viewport = v; }
		void setViewports(const Indium::Viewport *v, size_t count) override {
			if (count)
				_viewport = v[0];
		}
		void setViewports(const std::vector<Indium::Viewport> &v) override {
			if (!v.empty())
				_viewport = v[0];
		}
		void setScissorRect(const Indium::ScissorRect &r) override {
			_scissor[0] = (uint32_t)r.x, _scissor[1] = (uint32_t)r.y, _scissor[2] = (uint32_t)r.width, _scissor[3] = (uint32_t)r.height;
			_scissorOn = true;
		}
		void setScissorRects(const Indium::ScissorRect *r, size_t count) override {
			if (count)
				setScissorRect(r[0]);
		}
		void setScissorRects(const std::vector<Indium::ScissorRect> &r) override {
			if (!r.empty())
				setScissorRect(r[0]);
		}
		void setBlendColor(float r, float g, float b, float a) override { _blendColor[0] = r, _blendColor[1] = g, _blendColor[2] = b, _blendColor[3] = a; }
		void setDepthStencilState(std::shared_ptr<Indium::DepthStencilState> s) override { _ds = std::dynamic_pointer_cast<DepthStencilState>(s); }
		void setTriangleFillMode(Indium::TriangleFillMode m) override { _lines = m == Indium::TriangleFillMode::Lines; }
		void setStencilReferenceValue(uint32_t v) override { _sref[0] = _sref[1] = v; }
		void setStencilReferenceValue(uint32_t front, uint32_t back) override { _sref[0] = front, _sref[1] = back; }
		// the draws that follow add to the result at offset, which starts at zero once in each pass
		void setVisibilityResultMode(Indium::VisibilityResultMode mode, size_t offset) override {
			auto cb = _cb.lock();
			auto b = asBuffer(_pass.visibilityResultBuffer);

			_visMode = Indium::VisibilityResultMode::Disabled;
			if (mode == Indium::VisibilityResultMode::Disabled || !cb || !b)
				return;
			if (offset > b->length() || b->length() - offset < sizeof(uint64_t))
				return report("visibility result outside its buffer", -1);
			_visMode = mode, _visOff = b->offset() + (uint32_t)offset;
			cb->keepResource(b);
			if (!_vis)
				_vis = std::make_shared<Visibility>();
			// attachments have a single sample here, each of its pixels stands for all of them
			size_t samples = 1;
			for (auto &c: _pass.colorAttachments) {
				if (c.texture)
					samples = std::max(samples, c.texture->sampleCount());
			}
			if (_depth)
				samples = std::max(samples, _depth->sampleCount());
			cb->add([vis = _vis, off = _visOff, samples] {
				if (!vis->ids.count(off))
					vis->ids[off] = pdmtl_visibility_begin(off, (unsigned)samples);
			});
		}

		void drawPrimitives(Indium::PrimitiveType type, size_t start, size_t count, size_t instances, size_t baseInstance) override {
			draw(type, count, instances, 0, false, 2, (uint32_t)start, 0, (uint32_t)baseInstance);
		}
		void drawPrimitives(Indium::PrimitiveType type, size_t start, size_t count, size_t instances) override {
			drawPrimitives(type, start, count, instances, 0);
		}
		void drawPrimitives(Indium::PrimitiveType type, size_t start, size_t count) override {
			drawPrimitives(type, start, count, 1, 0);
		}

		void drawIndexedPrimitives(Indium::PrimitiveType type, size_t count, Indium::IndexType indexType, std::shared_ptr<Indium::Buffer> indexBuffer,
		                           size_t offset, size_t instances, int64_t baseVertex, size_t baseInstance) override {
			auto b = asBuffer(indexBuffer);

			if (!b)
				return;
			draw(type, count, instances, b->offset() + (uint32_t)offset, true, indexType == Indium::IndexType::UInt32 ? 4 : 2, 0,
			     (int32_t)baseVertex, (uint32_t)baseInstance, nullptr, 0, b);
		}
		void drawIndexedPrimitives(Indium::PrimitiveType type, size_t count, Indium::IndexType indexType, std::shared_ptr<Indium::Buffer> indexBuffer,
		                           size_t offset, size_t instances) override {
			drawIndexedPrimitives(type, count, indexType, indexBuffer, offset, instances, 0, 0);
		}
		void drawIndexedPrimitives(Indium::PrimitiveType type, size_t count, Indium::IndexType indexType, std::shared_ptr<Indium::Buffer> indexBuffer,
		                           size_t offset) override {
			drawIndexedPrimitives(type, count, indexType, indexBuffer, offset, 1, 0, 0);
		}

		void setVertexBytes(const void *bytes, size_t length, size_t index) override { bindBytes(_vbuf, PD_METAL_BUFS, bytes, length, index); }
		void setVertexBuffer(std::shared_ptr<Indium::Buffer> buffer, size_t offset, size_t index) override {
			bindBuffer(_vbuf, PD_METAL_BUFS, buffer, offset, index);
		}
		void setVertexBuffers(const std::vector<std::shared_ptr<Indium::Buffer>> &b, const std::vector<size_t> &o, Indium::Range<size_t> r) override {
			for (size_t i = 0; i < r.length; i++) {
				bindBuffer(_vbuf, PD_METAL_BUFS, b[i], o[i], r.start + i);
			}
		}
		void setVertexBufferOffset(size_t offset, size_t index) override { setOffset(_vbuf, PD_METAL_BUFS, offset, index); }
		// the attributeStride variants: the stride a dynamic-stride layout reads at the next draw
		void setVertexStride(size_t stride, size_t index) {
			if (index < PD_METAL_BUFS)
				_vbuf[index].stride = (uint32_t)stride;
		}
		void setVertexSamplerState(std::shared_ptr<Indium::SamplerState> s, size_t index) override {
			auto p = std::dynamic_pointer_cast<SamplerState>(s);
			if (index < 16)
				_vsamp[index] = p ? p->flags() : 0;
		}
		void setVertexSamplerState(std::shared_ptr<Indium::SamplerState> s, float, float, size_t index) override { setVertexSamplerState(s, index); }
		void setVertexSamplerStates(const std::vector<std::shared_ptr<Indium::SamplerState>> &s, Indium::Range<size_t> r) override {
			for (size_t i = 0; i < r.length; i++) {
				setVertexSamplerState(s[i], r.start + i);
			}
		}
		void setVertexSamplerStates(const std::vector<std::shared_ptr<Indium::SamplerState>> &s, const std::vector<float> &, const std::vector<float> &,
		                            Indium::Range<size_t> r) override {
			setVertexSamplerStates(s, r);
		}
		void setVertexTexture(std::shared_ptr<Indium::Texture> t, size_t index) override {
			if (index < PD_METAL_TEXS)
				_vtex[index] = asTexture(t);
		}
		void setVertexTextures(const std::vector<std::shared_ptr<Indium::Texture>> &t, Indium::Range<size_t> r) override {
			for (size_t i = 0; i < r.length; i++) {
				setVertexTexture(t[i], r.start + i);
			}
		}

		void setFragmentBytes(const void *bytes, size_t length, size_t index) override { bindBytes(_fbuf, PD_METAL_BUFS, bytes, length, index); }
		void setFragmentBuffer(std::shared_ptr<Indium::Buffer> buffer, size_t offset, size_t index) override {
			bindBuffer(_fbuf, PD_METAL_BUFS, buffer, offset, index);
		}
		void setFragmentBuffers(const std::vector<std::shared_ptr<Indium::Buffer>> &b, const std::vector<size_t> &o, Indium::Range<size_t> r) override {
			for (size_t i = 0; i < r.length; i++) {
				bindBuffer(_fbuf, PD_METAL_BUFS, b[i], o[i], r.start + i);
			}
		}
		void setFragmentBufferOffset(size_t offset, size_t index) override { setOffset(_fbuf, PD_METAL_BUFS, offset, index); }
		void setFragmentSamplerState(std::shared_ptr<Indium::SamplerState> s, size_t index) override {
			auto p = std::dynamic_pointer_cast<SamplerState>(s);
			if (index < 16)
				_samp[index] = p ? p->flags() : 0;
		}
		void setFragmentSamplerState(std::shared_ptr<Indium::SamplerState> s, float, float, size_t index) override { setFragmentSamplerState(s, index); }
		void setFragmentSamplerStates(const std::vector<std::shared_ptr<Indium::SamplerState>> &s, Indium::Range<size_t> r) override {
			for (size_t i = 0; i < r.length; i++) {
				setFragmentSamplerState(s[i], r.start + i);
			}
		}
		void setFragmentSamplerStates(const std::vector<std::shared_ptr<Indium::SamplerState>> &s, const std::vector<float> &, const std::vector<float> &,
		                              Indium::Range<size_t> r) override {
			setFragmentSamplerStates(s, r);
		}
		void setFragmentTexture(std::shared_ptr<Indium::Texture> t, size_t index) override {
			if (index < PD_METAL_TEXS)
				_ftex[index] = asTexture(t);
		}
		void setFragmentTextures(std::vector<std::shared_ptr<Indium::Texture>> &t, Indium::Range<size_t> r) override {
			for (size_t i = 0; i < r.length; i++) {
				setFragmentTexture(t[i], r.start + i);
			}
		}
		void useResource(std::shared_ptr<Indium::Resource>, Indium::ResourceUsage, Indium::RenderStages) override {}
		void useResources(const std::vector<std::shared_ptr<Indium::Resource>> &, Indium::ResourceUsage, Indium::RenderStages) override {}
		void useResource(std::shared_ptr<Indium::Resource>, Indium::ResourceUsage) override {}
		void useResources(const std::vector<std::shared_ptr<Indium::Resource>> &, Indium::ResourceUsage) override {}

	private:
		// LoadAction::Clear, before the pass's first draw
		static void clear(std::shared_ptr<Texture> t, Indium::ClearColor c) {
			struct PDDrawTex d;
			float v[4] = { (float)c.red, (float)c.green, (float)c.blue, (float)c.alpha };

			if (t->drawable()) {
				pdmtl_clear(t->drawable(), v[0], v[1], v[2], v[3]);
				return;
			}
			if (!t->describe(&d))
				return;
			pdmtl_fill(&d, v);
		}

	public:
		// arguments read from args at argOff when the draw runs, the index buffer as for drawIndexedPrimitives
		void drawIndirect(Indium::PrimitiveType type, bool indexed, Indium::IndexType indexType, std::shared_ptr<Indium::Buffer> indexBuffer,
		                  size_t indexOffset, std::shared_ptr<Indium::Buffer> args, size_t argOff) {
			auto a = asBuffer(args), b = indexed ? asBuffer(indexBuffer) : nullptr;

			if (!a || (indexed && !b))
				return;
			draw(type, 1, 1, indexed ? b->offset() + (uint32_t)indexOffset : 0, indexed,
			     indexType == Indium::IndexType::UInt32 ? 4 : 2, 0, 0, 0, a, a->offset() + (uint32_t)argOff, b);
		}

	private:
		void draw(Indium::PrimitiveType type, size_t count, size_t instances, uint32_t indexOff, bool indexed, uint32_t indexBytes,
		          uint32_t firstVertex, int32_t baseVertex, uint32_t baseInstance, std::shared_ptr<Buffer> args = nullptr,
		          uint32_t argOff = 0, std::shared_ptr<Buffer> indices = nullptr) {
			struct PDDrawRequest r;
			auto cb = _cb.lock();

			if (!_pipeline || !cb || !count)
				return;
			auto &desc = _pipeline->descriptor();
			auto vf = std::dynamic_pointer_cast<Function>(desc.vertexFunction), ff = std::dynamic_pointer_cast<Function>(desc.fragmentFunction);
			if (!vf || (!ff && desc.fragmentFunction))
				return;

			memset(&r, 0, sizeof(r));
			pdmtl_fn_ref(vf->fn(), &r.vfn, &r.vmOff, &r.vmSize);
			if (ff)
				pdmtl_fn_ref(ff->fn(), &r.ffn, &r.fmOff, &r.fmSize);
			r.prim = (uint32_t)type, r.count = (uint32_t)count, r.instances = (uint32_t)instances;
			r.indexed = indexed, r.indexOff = indexOff, r.indexBytes = indexBytes;
			fillBuffers(*cb, r.vbuf, _vbuf, PD_DRAW_BUFS);
			fillBuffers(*cb, r.fbuf, _fbuf, PD_DRAW_BUFS);
			fillBuffers(*cb, r.ext.vbufHigh, _vbuf, PD_DRAW_HIGH_BUFS, PD_DRAW_BUFS);
			fillBuffers(*cb, r.ext.fbufHigh, _fbuf, PD_DRAW_HIGH_BUFS, PD_DRAW_BUFS);
			for (size_t i = 0; i < PD_METAL_TEXS; i++) {
				bool high = i >= PD_DRAW_TEXS;
				size_t h = i - PD_DRAW_TEXS;

				if (_ftex[i] && _ftex[i]->describe(high ? &r.ext.ftexHigh[h] : &r.ftex[i])) {
					_ftex[i]->layout(high ? &r.ext.ftexLayoutHigh[h] : &r.ext.ftexLayout[i]);
					cb->keepResource(_ftex[i]);
				}
				if (_vtex[i] && _vtex[i]->describe(high ? &r.ext.vtexHigh[h] : &r.ext.vtex[i])) {
					_vtex[i]->layout(high ? &r.ext.vtexLayoutHigh[h] : &r.ext.vtexLayout[i]);
					cb->keepResource(_vtex[i]);
				}
			}
			memcpy(r.samp, _samp, sizeof(r.samp));
			memcpy(r.ext.vsamp, _vsamp, sizeof(r.ext.vsamp));

			// what Metal keeps on the encoder and the pipeline, in the request's extension
			{
				struct PDDrawExt *x = &r.ext;

				x->magic = PD_EXT_MAGIC, x->size = sizeof(*x);
				if (_depth && _depth->describe(&x->depth))
					cb->keepResource(_depth);
				x->depthState = _ds ? _ds->depthWord() : 0;
				x->stencil[0] = _ds ? _ds->stencilWord(false) : 0, x->stencil[1] = _ds ? _ds->stencilWord(true) : 0;
				x->stencilRef = (_sref[0] & 0xff) | (_sref[1] & 0xff) << 8;
				x->raster = PD_RASTER_SET | _cull | (_ccw ? PD_RASTER_CCW : 0) | (_lines ? PD_RASTER_LINES : 0) | (_clamp ? PD_RASTER_CLAMP : 0) |
				            (_scissorOn ? PD_RASTER_SCISSOR : 0);
				memcpy(x->scissor, _scissor, sizeof(x->scissor));
				memcpy(x->blendColor, _blendColor, sizeof(x->blendColor));
				x->depthBias = _bias[0], x->depthSlope = _bias[1], x->depthBiasClamp = _bias[2];
				x->firstVertex = firstVertex, x->baseInstance = baseInstance, x->baseVertex = baseVertex;
				if (desc.vertexDescriptor) {
					for (auto &a: desc.vertexDescriptor->attributes) {
						if (a.first >= PD_VERTEX_ATTRS)
							continue;
						x->attr[a.first].format = (uint8_t)a.second.format, x->attr[a.first].buffer = (uint8_t)a.second.bufferIndex;
						x->attr[a.first].offset = (uint16_t)a.second.offset;
					}
					for (auto &l: desc.vertexDescriptor->layouts) {
						if (l.first >= PD_VERTEX_ATTRS)
							continue;
						// MTLBufferLayoutStrideDynamic (all ones): the stride bound with the buffer, so every executor sees a fixed one
						uint32_t stride = l.second.stride >= UINT32_MAX ? _vbuf[l.first].stride : (uint32_t)l.second.stride;
						x->layout[l.first].stride = stride, x->layout[l.first].step = (uint8_t)l.second.stepFunction;
						x->layout[l.first].rate = (uint32_t)l.second.stepRate;
					}
					remapVertexBuffers(r, x, vf->fn());
				}
			}

			// colour attachment 0 is the target, 1-3 ride in rt[], 4-7 in the extension
			auto &c = _pass.colorAttachments;
			for (size_t i = 0; i < c.size() && i < PD_DRAW_RTS; i++) {
				struct PDDrawTex d;
				auto t = asTexture(c[i].texture);
				if (!t || !t->describe(&d))
					continue;
				cb->keepResource(t);
				if (i == 0) {
					r.targetOff = d.off, r.tw = d.w, r.th = d.h, r.tbpr = d.bpr, r.tfmt = d.fmt;
					r.blend = _pipeline->blend(0);
				} else if (i >= 4) {
					r.ext.rtHigh[i - 4] = d;
					r.ext.rtBlendHigh[i - 4] = _pipeline->blend(i);
				} else {
					r.rt[i] = d;
					r.rtBlend[i] = _pipeline->blend(i);
				}
			}
			// a depth-only pass: the depth texture sizes the draw and nothing takes colour
			if (!r.tw && r.ext.depth.w) {
				r.targetOff = r.ext.depth.off, r.tw = r.ext.depth.w, r.th = r.ext.depth.h;
				r.tbpr = r.ext.depth.bpr, r.tfmt = r.ext.depth.fmt;
				r.ext.raster |= PD_RASTER_NOCOLOR;
			}
			if (!r.tw) {
				auto t0 = c.empty() ? nullptr : c[0].texture;
				auto p0 = asTexture(t0);
				fprintf(stderr, "indium-pd: colour attachment 0: %s, type %d, format %d, %zux%zu, %zu samples\n",
				        !t0 ? "none" : !p0 ? "not ours" : "ours", t0 ? (int)t0->textureType() : -1, t0 ? (int)t0->pixelFormat() : -1,
				        t0 ? t0->width() : 0, t0 ? t0->height() : 0, t0 ? t0->sampleCount() : 0);
				return report("draw without a usable colour attachment 0", -1);
			}
			r.viewport[0] = _viewport.originX, r.viewport[1] = _viewport.originY;
			r.viewport[2] = _viewport.width, r.viewport[3] = _viewport.height;
			r.viewport[4] = _viewport.znear, r.viewport[5] = _viewport.zfar;
			// other buffers' jobs may run between these, so the result is chosen for each draw
			auto runCounted = [vis = _visMode == Indium::VisibilityResultMode::Disabled ? nullptr : _vis, off = _visOff,
			                   exact = _visMode == Indium::VisibilityResultMode::Counting](struct PDDrawRequest &r) {
				if (vis)
					pdmtl_visibility_use(vis->ids[off], exact);
				runDraw(r);
				if (vis)
					pdmtl_visibility_use(0, 0);
			};
			const struct pdmtl_argref *refs;
			if (pdmtl_fn_argrefs(vf->fn(), &refs) || (ff && pdmtl_fn_argrefs(ff->fn(), &refs))) {
				std::weak_ptr<CommandBuffer> weak = cb;
				cb->add([r, args, argOff, indices, vf, ff, weak, runCounted]() mutable {
					std::vector<std::shared_ptr<void>> keep;
					bool ok = !args || indirectDraw(r, argOff);

					ok = ok && bindArguments(vf->fn(), { r.vbuf, r.ext.vbufHigh, PD_DRAW_BUFS, r.ext.vtex, r.ext.vtexLayout, r.ext.vsamp, r.ext.layout }, keep);
					ok = ok && (!ff || bindArguments(ff->fn(), { r.fbuf, r.ext.fbufHigh, PD_DRAW_BUFS, r.ftex, r.ext.ftexLayout, r.samp, nullptr }, keep));
					if (ok)
						runCounted(r);
					if (auto cb = weak.lock()) {
						for (auto &k: keep)
							cb->keepResource(k);
					}
				});
				return;
			}
			// the index and argument buffers live until the draw has run, as a command buffer keeps what it uses
			if (args)
				cb->add([r, args, argOff, indices, runCounted]() mutable {
					if (indirectDraw(r, argOff))
						runCounted(r);
				});
			else
				cb->add([r, indices, runCounted]() mutable { runCounted(r); });
		}

	public:
		// tile shading (pd-tile.hpp): its own bindings, run in order with the draws
		void setTileFunction(std::shared_ptr<Function> f) { _tileFn = f; }
		void setTileBuffer(std::shared_ptr<Indium::Buffer> b, size_t offset, size_t index) { bindBuffer(_tbuf, PD_CS_BUFS, b, offset, index); }
		void setTileBytes(const void *bytes, size_t length, size_t index) { bindBytes(_tbuf, PD_CS_BUFS, bytes, length, index); }
		void setTileTexture(std::shared_ptr<Indium::Texture> t, size_t index) {
			if (index < PD_DRAW_TEXS)
				_ttex[index] = asTexture(t);
		}
		void setTileSamplerState(std::shared_ptr<Indium::SamplerState> s, size_t index) {
			auto p = std::dynamic_pointer_cast<SamplerState>(s);
			if (index < 16)
				_tsamp[index] = p ? p->flags() : 0;
		}
		void setTileThreadgroupMemoryLength(size_t length, size_t index) {
			if (index < 4)
				_ttgmem[index] = (uint32_t)length;
		}
		void dispatchThreadsPerTile(Indium::Size tpt) {
			struct PDTileRequest r;
			auto cb = _cb.lock();
			auto &c = _pass.colorAttachments;

			if (!_tileFn || !cb)
				return;
			memset(&r, 0, sizeof(r));
			pdmtl_fn_ref(_tileFn->fn(), &r.fn, &r.mOff, &r.mSize);
			r.tpt[0] = (uint32_t)tpt.width, r.tpt[1] = (uint32_t)tpt.height, r.tpt[2] = (uint32_t)(tpt.depth ? tpt.depth : 1);
			memcpy(r.tgmem, _ttgmem, sizeof(r.tgmem));
			fillBuffers(*cb, r.buf, _tbuf, PD_CS_BUFS);
			r.ext.magic = PD_EXT_MAGIC, r.ext.size = sizeof(r.ext);
			for (size_t i = 0; i < PD_DRAW_TEXS; i++) {
				if (_ttex[i] && _ttex[i]->describe(&r.tex[i])) {
					_ttex[i]->layout(&r.ext.texLayout[i]);
					cb->keepResource(_ttex[i]);
				}
			}
			memcpy(r.samp, _tsamp, sizeof(r.samp));
			// the implicit imageblock: the pass's colour attachments, tiled from attachment 0's size
			for (size_t i = 0; i < c.size() && i < 4; i++) {
				auto t = asTexture(c[i].texture);
				if (!t || !t->describe(&r.rt[i]))
					continue;
				cb->keepResource(t);
				if (i == 0) {
					r.tilesX = (uint32_t)((t->width() + PD_TILE_SIZE - 1) / PD_TILE_SIZE);
					r.tilesY = (uint32_t)((t->height() + PD_TILE_SIZE - 1) / PD_TILE_SIZE);
				}
			}
			cb->add([r]() mutable { runTile(r); });
		}

	private:
		std::shared_ptr<Function> _tileFn;
		Binding _tbuf[PD_CS_BUFS];
		std::shared_ptr<Texture> _ttex[PD_DRAW_TEXS];
		uint32_t _tsamp[16] = {}, _ttgmem[4] = {};

		std::weak_ptr<CommandBuffer> _cb;
		Indium::RenderPassDescriptor _pass;
		std::shared_ptr<RenderPipelineState> _pipeline;
		Indium::Viewport _viewport {};
		// vertex buffers only the vertex descriptor reads (stage_in) may sit above the request's slots (sokol puts
		// them at 23 up): each moves to a free low slot, with its attributes and layout
		void remapVertexBuffers(struct PDDrawRequest &r, struct PDDrawExt *x, struct pdmtl_fn *fn) {
			// what an argument buffer names is bound later, its index only looks free
			const struct pdmtl_argref *refs;
			uint32_t taken = 0;
			for (int i = 0, n = pdmtl_fn_argrefs(fn, &refs); i < n; i++)
				taken |= refs[i].kind == PDMTL_ARG_BUFFER ? 1u << refs[i].slot : 0;
			for (unsigned b = PD_DRAW_BUFS; b < PD_METAL_BUFS && b < PD_VERTEX_ATTRS; b++) {
				bool used = false;
				for (unsigned a = 0; a < PD_VERTEX_ATTRS; a++)
					used |= x->attr[a].format && x->attr[a].buffer == b;
				if (!used || !_vbuf[b].size)
					continue;
				unsigned s = 0;
				while (s < PD_DRAW_BUFS && (r.vbuf[s].size || x->layout[s].stride || taken >> s & 1))
					s++;
				if (s == PD_DRAW_BUFS)
					return;
				r.vbuf[s].id = s + 1, r.vbuf[s].off = _vbuf[b].off, r.vbuf[s].size = _vbuf[b].size;
				x->layout[s] = x->layout[b];
				memset(&x->layout[b], 0, sizeof(x->layout[b]));
				for (unsigned a = 0; a < PD_VERTEX_ATTRS; a++) {
					if (x->attr[a].format && x->attr[a].buffer == b)
						x->attr[a].buffer = (uint8_t)s;
				}
			}
		}

		Binding _vbuf[PD_METAL_BUFS], _fbuf[PD_METAL_BUFS];
		std::shared_ptr<Texture> _ftex[PD_METAL_TEXS], _vtex[PD_METAL_TEXS], _depth;
		uint32_t _samp[16] = {}, _vsamp[16] = {};
		std::shared_ptr<DepthStencilState> _ds;
		uint32_t _cull = 0, _scissor[4] = {}, _sref[2] = {};
		bool _ccw = false, _clamp = false, _lines = false, _scissorOn = false;
		float _blendColor[4] = {}, _bias[3] = {};
		Indium::VisibilityResultMode _visMode = Indium::VisibilityResultMode::Disabled;
		uint32_t _visOff = 0;
		std::shared_ptr<Visibility> _vis;
	};

	class ComputeEncoder: public Indium::ComputeCommandEncoder {
	public:
		ComputeEncoder(std::shared_ptr<CommandBuffer> cb, Indium::DispatchType type): _cb(cb), _type(type) {}

		void endEncoding() override {}
		void setComputePipelineState(std::shared_ptr<Indium::ComputePipelineState> s) override {
			_pipeline = std::dynamic_pointer_cast<ComputePipelineState>(s);
		}
		void setBuffer(std::shared_ptr<Indium::Buffer> buffer, size_t offset, size_t index) override { bindBuffer(_buf, PD_CS_BUFS, buffer, offset, index); }
		void setBuffers(const std::vector<std::shared_ptr<Indium::Buffer>> &b, const std::vector<size_t> &o, Indium::Range<size_t> r) override {
			for (size_t i = 0; i < r.length; i++) {
				bindBuffer(_buf, PD_CS_BUFS, b[i], o[i], r.start + i);
			}
		}
		void setBufferOffset(size_t offset, size_t index) override { setOffset(_buf, PD_CS_BUFS, offset, index); }
		void setBytes(const void *bytes, size_t length, size_t index) override { bindBytes(_buf, PD_CS_BUFS, bytes, length, index); }
		void setSamplerState(std::shared_ptr<Indium::SamplerState> s, size_t index) override {
			auto p = std::dynamic_pointer_cast<SamplerState>(s);
			if (index < 16)
				_samp[index] = p ? p->flags() : 0;
		}
		void setSamplerState(std::shared_ptr<Indium::SamplerState> s, float, float, size_t index) override { setSamplerState(s, index); }
		void setSamplerStates(const std::vector<std::shared_ptr<Indium::SamplerState>> &s, Indium::Range<size_t> r) override {
			for (size_t i = 0; i < r.length; i++) {
				setSamplerState(s[i], r.start + i);
			}
		}
		void setSamplerStates(const std::vector<std::shared_ptr<Indium::SamplerState>> &s, const std::vector<float> &, const std::vector<float> &,
		                      Indium::Range<size_t> r) override {
			setSamplerStates(s, r);
		}
		void setTexture(std::shared_ptr<Indium::Texture> t, size_t index) override {
			if (index < PD_METAL_TEXS)
				_tex[index] = asTexture(t);
		}
		void setTextures(const std::vector<std::shared_ptr<Indium::Texture>> &t, Indium::Range<size_t> r) override {
			for (size_t i = 0; i < r.length; i++) {
				setTexture(t[i], r.start + i);
			}
		}
		void setThreadgroupMemoryLength(size_t length, size_t index) override {
			if (index < 4)
				_tgmem[index] = (uint32_t)length;
		}
		void dispatchThreadgroups(Indium::Size groups, Indium::Size tpg) override { dispatch(groups, tpg, false); }
		// threadgroupsPerGrid read from args at argOff when the dispatch runs
		void dispatchIndirect(std::shared_ptr<Indium::Buffer> args, size_t argOff, Indium::Size tpg) {
			if (auto a = asBuffer(args))
				dispatch({ 1, 1, 1 }, tpg, false, a, a->offset() + (uint32_t)argOff);
		}
		void dispatchThreads(Indium::Size threads, Indium::Size tpg) override { dispatch(threads, tpg, true); }
		void setImageblockSize(size_t width, size_t height) override { _ib[0] = (uint32_t)width, _ib[1] = (uint32_t)height; }
		void setStageInRegion(Indium::Region) override {}
		Indium::DispatchType dispatchType() override { return _type; }

	private:
		void dispatch(Indium::Size grid, Indium::Size tpg, bool threads, std::shared_ptr<Buffer> args = nullptr, uint32_t argOff = 0) {
			struct PDComputeRequest r;
			auto cb = _cb.lock();

			if (!_pipeline || !cb)
				return;
			memset(&r, 0, sizeof(r));
			pdmtl_fn_ref(_pipeline->function()->fn(), &r.fn, &r.mOff, &r.mSize);
			r.threads = threads;
			r.grid[0] = grid.width, r.grid[1] = grid.height, r.grid[2] = grid.depth;
			r.tpg[0] = tpg.width, r.tpg[1] = tpg.height, r.tpg[2] = tpg.depth;
			memcpy(r.tgmem, _tgmem, sizeof(r.tgmem));
			r.imageblock[0] = _ib[0], r.imageblock[1] = _ib[1];
			fillBuffers(*cb, r.buf, _buf, PD_CS_BUFS);
			r.ext.magic = PD_EXT_MAGIC, r.ext.size = sizeof(r.ext);
			for (size_t i = 0; i < PD_METAL_TEXS; i++) {
				bool high = i >= PD_DRAW_TEXS;
				size_t h = i - PD_DRAW_TEXS;

				if (_tex[i] && _tex[i]->describe(high ? &r.ext.texHigh[h] : &r.tex[i])) {
					_tex[i]->layout(high ? &r.ext.texLayoutHigh[h] : &r.ext.texLayout[i]);
					cb->keepResource(_tex[i]);
				}
			}
			memcpy(r.samp, _samp, sizeof(r.samp));
			auto f = _pipeline->function();
			const struct pdmtl_argref *refs;
			if (pdmtl_fn_argrefs(f->fn(), &refs)) {
				std::weak_ptr<CommandBuffer> weak = cb;
				cb->add([r, args, argOff, f, weak]() mutable {
					std::vector<std::shared_ptr<void>> keep;

					if ((!args || indirectDispatch(r, argOff)) &&
					    bindArguments(f->fn(), { r.buf, nullptr, PD_CS_BUFS, r.tex, r.ext.texLayout, r.samp, nullptr }, keep))
						runCompute(r);
					if (auto cb = weak.lock()) {
						for (auto &k: keep)
							cb->keepResource(k);
					}
				});
				return;
			}
			if (args)
				cb->add([r, args, argOff]() mutable {
					if (indirectDispatch(r, argOff))
						runCompute(r);
				});
			else
				cb->add([r]() mutable { runCompute(r); });
		}

		std::weak_ptr<CommandBuffer> _cb;
		Indium::DispatchType _type;
		std::shared_ptr<ComputePipelineState> _pipeline;
		Binding _buf[PD_CS_BUFS];
		std::shared_ptr<Texture> _tex[PD_METAL_TEXS];
		uint32_t _samp[16] = {}, _tgmem[4] = {}, _ib[2] = {};
	};

	// blits are byte copies in the arena, done in order with the other jobs
	class BlitEncoder: public Indium::BlitCommandEncoder {
	public:
		BlitEncoder(std::shared_ptr<CommandBuffer> cb): _cb(cb) {}

		void endEncoding() override {}
		void copy(std::shared_ptr<Indium::Buffer> src, size_t srcOff, std::shared_ptr<Indium::Buffer> dst, size_t dstOff, size_t size) override {
			auto s = asBuffer(src), d = asBuffer(dst);
			add([=] {
				size_t n = size;

				// a copy past either buffer is what Metal's validation refuses, here it would run off the arena
				if (srcOff > s->length() || dstOff > d->length() || n > s->length() - srcOff || n > d->length() - dstOff) {
					static int reported;

					n = srcOff > s->length() || dstOff > d->length() ? 0 : std::min(s->length() - srcOff, d->length() - dstOff);
					if (reported++ < 4)
						fprintf(stderr, "indium-pd: blit of %zu bytes at %zu to %zu runs past a buffer (%zu, %zu bytes), cut to %zu\n", (size_t)size,
						        (size_t)srcOff, (size_t)dstOff, (size_t)s->length(), (size_t)d->length(), n);
				}
				// blits run on the CPU against the arena: what the GPU wrote comes back first
				pdmtl_sync(s->offset() + (uint32_t)srcOff, (uint32_t)n);
				pdmtl_sync(d->offset() + (uint32_t)dstOff, (uint32_t)n);
				memmove((uint8_t *)d->contents() + dstOff, (uint8_t *)s->contents() + srcOff, n);
				pdmtl_modified(d->offset() + (uint32_t)dstOff, (uint32_t)n);
			});
		}
		void copy(std::shared_ptr<Indium::Buffer> src, size_t srcOff, size_t srcBpr, size_t srcBpi, Indium::Size size,
		          std::shared_ptr<Indium::Texture> dst, size_t slice, size_t level, Indium::Origin origin, Indium::BlitOption) override {
			auto s = asBuffer(src);
			auto d = asTexture(dst);
			add([=] {
				pdmtl_sync(s->offset(), (uint32_t)s->length());
				d->pullSurface();
				if (getenv("PD_INDIUM_TRACE")) {
					static int shown;

					if (shown++ < 60)
						fprintf(stderr, "PD-INDIUM blit buffer->texture fmt %d %zux%zux%zu at %zu,%zu off %zu bpr %zu bpi %zu buffer %zu bytes\n", (int)d->pixelFormat(),
						        (size_t)size.width, (size_t)size.height, (size_t)size.depth, (size_t)origin.x, (size_t)origin.y, (size_t)srcOff, (size_t)srcBpr,
						        (size_t)srcBpi, (size_t)s->length());
				}
				d->replaceRegion(Indium::Region { origin, size }, level, slice, (uint8_t *)s->contents() + srcOff, srcBpr, srcBpi);
			}, d);
		}
		void copy(std::shared_ptr<Indium::Texture> src, size_t slice, size_t level, Indium::Origin origin, Indium::Size size, std::shared_ptr<Indium::Buffer> dst,
		          size_t dstOff, size_t dstBpr, size_t dstBpi, Indium::BlitOption options) override {
			auto s = asTexture(src);
			auto d = asBuffer(dst);
			auto f = s->pixelFormat();
			bool combined = f == Indium::PixelFormat::Depth32Float_Stencil8 || f == Indium::PixelFormat::Depth24Unorm_Stencil8;

			// one plane of a combined depth/stencil texture: depth as float32, stencil as a byte
			if (combined && options != Indium::BlitOption::None) {
				bool depthPlane = (options & Indium::BlitOption::DepthFromDepthStencil) == Indium::BlitOption::DepthFromDepthStencil;
				add([=] {
					size_t bpp = formatBytes(f);
					if (level >= s->levels())
						return;
					s->pullSurface();
					pdmtl_sync(s->offset(), s->totalBytes());
					pdmtl_sync(d->offset(), (uint32_t)d->length());
					for (size_t y = 0; y < size.height; y++) {
						const uint8_t *row = s->levelBytes(level, slice) + (origin.y + y) * s->levelBytesPerRow(level) + origin.x * bpp;
						uint8_t *out = (uint8_t *)d->contents() + dstOff + y * dstBpr;

						for (size_t x = 0; x < size.width; x++) {
							const uint8_t *p = row + x * bpp;
							uint32_t w;

							if (!depthPlane) {
								out[x] = f == Indium::PixelFormat::Depth32Float_Stencil8 ? p[4] : p[3];
							} else if (f == Indium::PixelFormat::Depth32Float_Stencil8) {
								memcpy(out + x * 4, p, 4);
							} else {
								float v;
								memcpy(&w, p, 4);
								v = (w & 0xffffff) / 16777215.0f;
								memcpy(out + x * 4, &v, 4);
							}
						}
					}
				});
				return;
			}
			add([=] {
				// in blocks for a compressed format: the buffer's rows are then rows of blocks
				auto pf = s->pixelFormat();
				size_t bpp = formatBytes(pf), blk = formatBlock(pf), depth = size.depth ? size.depth : 1;
				size_t rows = formatRows(pf, size.height), row = formatRowBytes(pf, size.width);
				size_t image = dstBpi ? dstBpi : dstBpr * rows;
				bool is3d = s->textureType() == Indium::TextureType::e3D;
				if (level >= s->levels())
					return;
					s->pullSurface();
					pdmtl_sync(s->offset(), s->totalBytes());
				pdmtl_sync(d->offset(), (uint32_t)d->length());
				// a 3D region's depth slices are the texture's slices, bytesPerImage apart in the buffer
				for (size_t z = 0; z < depth; z++) {
					const uint8_t *from = s->levelBytes(level, is3d ? origin.z + z : slice);

					for (size_t y = 0; y < rows; y++) {
						memcpy((uint8_t *)d->contents() + dstOff + z * image + y * dstBpr,
						       from + (origin.y / blk + y) * s->levelBytesPerRow(level) + origin.x / blk * bpp, row);
					}
				}
				if (dstOff < d->length())
					pdmtl_modified(d->offset() + (uint32_t)dstOff, (uint32_t)std::min(depth * image, d->length() - dstOff));
			});
		}
		void copy(std::shared_ptr<Indium::Texture> src, std::shared_ptr<Indium::Texture> dst) override {
			auto s = asTexture(src), d = asTexture(dst);
			add([=] {
				s->pullSurface();
				d->pullSurface();
				if (s->levels() == 1 && d->levels() == 1 && s->totalBytes() == d->totalBytes() && s->width() == d->width() && s->height() == d->height() &&
				    s->textureType() == Indium::TextureType::e2D && d->textureType() == Indium::TextureType::e2D &&
				    copyOnGPU(*s, 0, 0, { 0, 0, 0 }, *d, 0, 0, { 0, 0, 0 }, s->width(), s->height()))
					return;
				pdmtl_sync(s->offset(), s->totalBytes());
				pdmtl_sync(d->offset(), d->totalBytes());
				memcpy(d->bytes(), s->bytes(), std::min(s->totalBytes(), d->totalBytes()));
				pdmtl_dirty(d->offset(), d->totalBytes());
			}, d);
		}
		// whole levels and slices: each one a region the size of the source level
		void copy(std::shared_ptr<Indium::Texture> src, size_t sslice, size_t slevel, std::shared_ptr<Indium::Texture> dst, size_t dslice,
		          size_t dlevel, size_t sliceCount, size_t levelCount) override {
			for (size_t k = 0; k < levelCount; k++) {
				size_t w = std::max<size_t>(src->width() >> (slevel + k), 1), h = std::max<size_t>(src->height() >> (slevel + k), 1);
				for (size_t i = 0; i < sliceCount; i++)
					copy(src, sslice + i, slevel + k, Indium::Origin { 0, 0, 0 }, Indium::Size { w, h, 1 }, dst, dslice + i, dlevel + k,
					     Indium::Origin { 0, 0, 0 });
			}
		}
		void copy(std::shared_ptr<Indium::Texture> src, size_t sslice, size_t slevel, Indium::Origin so, Indium::Size size, std::shared_ptr<Indium::Texture> dst,
		          size_t dslice, size_t dlevel, Indium::Origin dorg) override {
			auto s = asTexture(src), d = asTexture(dst);
			add([=] {
				// in blocks for a compressed format
				auto pf = s->pixelFormat();
				size_t bpp = formatBytes(pf), blk = formatBlock(pf), rows = formatRows(pf, size.height), row = formatRowBytes(pf, size.width);
				if (slevel >= s->levels() || dlevel >= d->levels())
					return;
				s->pullSurface();
				d->pullSurface();
				// the region has to lie inside both levels, as Metal's validation insists: a larger one would run off the arena
				size_t sh = formatRows(pf, std::max<size_t>(s->height() >> slevel, 1)), dh = formatRows(pf, std::max<size_t>(d->height() >> dlevel, 1));
				size_t sw = formatRowBytes(pf, std::max<size_t>(s->width() >> slevel, 1)), dw = formatRowBytes(pf, std::max<size_t>(d->width() >> dlevel, 1));
				size_t sx = so.x / blk * bpp, dx = dorg.x / blk * bpp, sy = so.y / blk, dy = dorg.y / blk;
				size_t n = sx >= sw || dx >= dw ? 0 : std::min({ row, sw - sx, dw - dx });
				size_t r = sy >= sh || dy >= dh ? 0 : std::min({ rows, sh - sy, dh - dy });

				if (n != row || r != rows) {
					static int reported;

					if (reported++ < 4)
						fprintf(stderr, "indium-pd: texture copy of %zux%zu rows at %zu,%zu to %zu,%zu is not inside both levels (%zux%zu to %zux%zu), cut to %zux%zu\n",
						        row, rows, sx, sy, dx, dy, sw, sh, dw, dh, n, r);
				}
				if (n == row && r == rows && copyOnGPU(*s, sslice, slevel, so, *d, dslice, dlevel, dorg, size.width, size.height))
					return;
				pdmtl_sync(s->offset(), s->totalBytes());
				pdmtl_sync(d->offset(), d->totalBytes());
				for (size_t y = 0; y < r; y++) {
					memcpy(d->levelBytes(dlevel, dslice) + (dy + y) * d->levelBytesPerRow(dlevel) + dx,
					       s->levelBytes(slevel, sslice) + (sy + y) * s->levelBytesPerRow(slevel) + sx, n);
				}
				pdmtl_dirty(d->offset(), d->totalBytes());
			}, d);
		}
		void fillBuffer(std::shared_ptr<Indium::Buffer> buffer, Indium::Range<size_t> range, uint8_t value) override {
			auto b = asBuffer(buffer);
			add([=] {
				pdmtl_sync(b->offset() + (uint32_t)range.start, (uint32_t)range.length);
				memset((uint8_t *)b->contents() + range.start, value, range.length);
				pdmtl_modified(b->offset() + (uint32_t)range.start, (uint32_t)range.length);
			});
		}
		void generateMipmapsForTexture(std::shared_ptr<Indium::Texture> texture) override {
			auto t = asTexture(texture);
			struct PDDrawTex d;
			struct PDTexLayout l;

			if (!t || !t->describe(&d))
				return;
			t->layout(&l);
			add([d, l] { pdmtl_generate_mipmaps(&d, &l); });
		}

	private:
		void add(Job job, std::shared_ptr<Texture> written = nullptr) {
			if (auto cb = _cb.lock()) {
				cb->add(std::move(job));
				cb->noteSurfaceWrite(written);
			}
		}

		std::weak_ptr<CommandBuffer> _cb;
	};

	std::shared_ptr<Indium::CommandBuffer> CommandQueue::commandBuffer() {
		return std::make_shared<CommandBuffer>(_device.lock(), shared_from_this());
	}

	std::shared_ptr<Indium::RenderCommandEncoder> CommandBuffer::renderCommandEncoder(const Indium::RenderPassDescriptor &descriptor) {
		return std::make_shared<RenderEncoder>(shared_from_this(), descriptor);
	}

	std::shared_ptr<Indium::BlitCommandEncoder> CommandBuffer::blitCommandEncoder() {
		return std::make_shared<BlitEncoder>(shared_from_this());
	}

	std::shared_ptr<Indium::BlitCommandEncoder> CommandBuffer::blitCommandEncoder(const Indium::BlitPassDescriptor &) {
		return blitCommandEncoder();
	}

	std::shared_ptr<Indium::ComputeCommandEncoder> CommandBuffer::computeCommandEncoder() {
		return computeCommandEncoder(Indium::DispatchType::Serial);
	}

	std::shared_ptr<Indium::ComputeCommandEncoder> CommandBuffer::computeCommandEncoder(const Indium::ComputePassDescriptor &descriptor) {
		return computeCommandEncoder(descriptor.dispatchType);
	}

	std::shared_ptr<Indium::ComputeCommandEncoder> CommandBuffer::computeCommandEncoder(Indium::DispatchType type) {
		return std::make_shared<ComputeEncoder>(shared_from_this(), type);
	}

	// on the clock of mach_absolute_time
	static double hostSeconds() {
#ifdef __APPLE__
		return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9;
#else
		return (double)nowUs() / 1e6;
#endif
	}

	void CommandBuffer::commit() {
		auto d = _device.lock();

		_committed = hostSeconds();
		if (!d)
			return;
		for (auto &t: _surfaceWrites) {
			if (auto link = t->surfaceLink(); link && link->begin)
				link->begin();
		}
		for (auto &u: _drawableUses) {
			std::lock_guard<std::mutex> lock(u->mu);
			u->last = shared_from_this();
		}
		_drawableUses.clear();
		d->submit(shared_from_this());
	}

	void CommandBuffer::presentDrawable(std::shared_ptr<Indium::Drawable> drawable) {
		_present.push_back(drawable);
	}

	void CommandBuffer::addScheduledHandler(Handler handler) {
		_scheduled.push_back(std::move(handler));
	}

	void CommandBuffer::noteDrawable(const std::shared_ptr<Texture> &texture) {
		if (auto use = texture ? texture->drawableUse() : nullptr)
			_drawableUses.insert(std::move(use));
	}

	bool CommandBuffer::afterJobs(Job f) {
		std::lock_guard<std::mutex> lock(_mu);

		if (_jobsDone)
			return false;
		_afterJobs.push_back(std::move(f));
		return true;
	}

	void CommandBuffer::noteSurfaceWrite(std::shared_ptr<Texture> texture) {
		noteDrawable(texture);
		auto owner = texture ? texture->surfaceOwner() : nullptr;
		if (owner && std::find(_surfaceWrites.begin(), _surfaceWrites.end(), owner) == _surfaceWrites.end())
			_surfaceWrites.push_back(std::move(owner));
	}

	void CommandBuffer::keepResource(const std::shared_ptr<Texture> &texture) {
		if (!texture)
			return;
		_resources.insert(texture);
		noteDrawable(texture);
		auto owner = texture->surfaceOwner();
		if (owner && std::find(_surfaceUses.begin(), _surfaceUses.end(), owner) == _surfaceUses.end())
			_surfaceUses.push_back(std::move(owner));
	}

	void CommandBuffer::addCompletedHandler(Handler handler) {
		_completed.push_back(std::move(handler));
	}

	void CommandBuffer::waitUntilCompleted() {
		std::unique_lock<std::mutex> lock(_mu);

		_cv.wait(lock, [this] { return _done; });
	}

	// MetalExtras.mm sets it: a layer may already show a surface that was written just now
	__attribute__((visibility("hidden"))) void (*surfacesWritten)(void);

	void CommandBuffer::pushSurfaces() {
		if (!_surfacesStale || _surfaceWrites.empty())
			return;
		_surfacesStale = false;
		for (auto &t: _surfaceWrites) {
			if (auto link = t->surfaceLink(); link && link->push) {
				pdmtl_sync(t->offset(), t->totalBytes());
				link->push(t->bytes(), t->bytesPerRow());
			}
		}
		if (surfacesWritten)
			surfacesWritten();
	}

	void CommandBuffer::pullSurfaces() {
		for (auto &t: _surfaceUses)
			t->pullSurface();
		for (auto &t: _surfaceWrites)
			t->pullSurface();
	}

	bool CommandBuffer::execute() {
		auto self = shared_from_this();

		if (!_started) {
			_started = true;
			// scheduling is the wait in the device's queue
			kernelStart = _committed;
			kernelEnd = hostSeconds();
			for (auto &h: _scheduled) {
				h(self);
			}
			_start = hostSeconds();
			for (auto &w: _waits)
				w.readyAtStart = w.ready();
			// surfaces are read now rather than at encoding, when work queued before this buffer had yet to change them
			pullSurfaces();
		}
		for (;;) {
			for (; _nextWait < _waits.size() && _waits[_nextWait].job == _nextJob; _nextWait++) {
				auto &w = _waits[_nextWait];

				if (w.readyAtStart)
					continue;
				// other queues run meanwhile: they see this buffer's surfaces, and it sees what they wrote
				pdmtl_finish();
				pushSurfaces();
				if (!w.ready())
					return false;
				pullSurfaces();
			}
			if (_nextJob == _jobs.size())
				break;
			_surfacesStale = true;
			_jobs[_nextJob++]();
		}
		for (auto &d: _present) {
			d->present();
		}
		for (;;) {
			std::vector<Job> after;
			{
				std::lock_guard<std::mutex> lock(_mu);
				after.swap(_afterJobs);
				if (after.empty()) {
					_jobsDone = true;
					break;
				}
			}
			for (auto &f: after)
				f();
		}
		// the batch goes to the GPU, buffers it wrote come back for the CPU
		uint64_t finishStart = profiling() ? nowUs() : 0;
		pdmtl_finish();
		if (finishStart)
			profileFinish(nowUs() - finishStart);
		// what it rendered into surfaces goes back to them, before anyone is told the work completed
		pushSurfaces();
		for (auto &t: _surfaceWrites) {
			if (auto link = t->surfaceLink(); link && link->end)
				link->end();
		}
		gpuStart = _start;
		gpuEnd = hostSeconds();
		_surfaceWrites.clear();
		_surfaceUses.clear();
		_jobs.clear();
		_waits.clear();
		_resources.clear();
		_present.clear();
		for (auto &h: _completed) {
			h(self);
		}
		{
			std::lock_guard<std::mutex> lock(_mu);
			_done = true;
		}
		_cv.notify_all();
		return true;
	}
};

namespace IndiumPD {
	bool addStep(std::shared_ptr<Indium::CommandBuffer> commandBuffer, std::function<void()> step) {
		auto cb = std::dynamic_pointer_cast<CommandBuffer>(commandBuffer);

		if (cb)
			cb->add(std::move(step));
		return cb != nullptr;
	}

	// for MetalExtras.mm, in the same library
	__attribute__((visibility("hidden"))) void addWait(std::shared_ptr<Indium::CommandBuffer> commandBuffer, std::function<bool()> ready) {
		if (auto cb = std::dynamic_pointer_cast<CommandBuffer>(commandBuffer))
			cb->addWait(std::move(ready));
	}

	__attribute__((visibility("hidden"))) void eventSignaled() {
		Device::eventSignaled();
	}

	// for MetalExtras.mm, in the same library
	__attribute__((visibility("hidden"))) double commandTime(std::shared_ptr<Indium::CommandBuffer> commandBuffer, bool gpu, bool end) {
		auto cb = std::dynamic_pointer_cast<CommandBuffer>(commandBuffer);

		if (!cb)
			return 0;
		return gpu ? (end ? cb->gpuEnd : cb->gpuStart) : (end ? cb->kernelEnd : cb->kernelStart);
	}

	// for MTLDrawable.mm, in the same library: shows the drawable once the committed buffer that uses it has run, as
	// -[MTLDrawable present] does, also from that buffer's own scheduled handler. shown is called after that
	__attribute__((visibility("hidden"))) void presentAfterUse(std::shared_ptr<Indium::Drawable> drawable, std::function<void()> shown) {
		auto d = std::dynamic_pointer_cast<Drawable>(drawable);
		auto show = [drawable, shown] {
			drawable->present();
			shown();
		};
		std::shared_ptr<CommandBuffer> last;

		if (d) {
			auto use = std::static_pointer_cast<Texture>(d->texture())->drawableUse();
			std::lock_guard<std::mutex> lock(use->mu);
			last = use->last.lock();
		}
		if (!last || !last->afterJobs(show))
			show();
	}

	void finishSubmitted() {
		pdmtl_finish();
	}

	// for MetalExtras.mm, in the same library
	__attribute__((visibility("hidden"))) void pushSurfaces(const std::weak_ptr<Indium::CommandBuffer> &commandBuffer) {
		if (auto cb = std::dynamic_pointer_cast<CommandBuffer>(commandBuffer.lock()))
			cb->pushSurfaces();
	}

	void setStoreAction(std::shared_ptr<Indium::RenderCommandEncoder> encoder, int attachment, Indium::StoreAction action) {
		if (auto r = dynamic_cast<RenderEncoder *>(encoder.get()))
			r->setStoreAction(attachment, action);
	}

	void setVertexStride(std::shared_ptr<Indium::RenderCommandEncoder> encoder, size_t stride, size_t index) {
		if (auto r = dynamic_cast<RenderEncoder *>(encoder.get()))
			r->setVertexStride(stride, index);
	}

	static RenderEncoder *tileEncoder(const std::shared_ptr<Indium::RenderCommandEncoder> &e) {
		return dynamic_cast<RenderEncoder *>(e.get());
	}

	bool setTileFunction(std::shared_ptr<Indium::RenderCommandEncoder> e, std::shared_ptr<Indium::Function> f) {
		auto r = tileEncoder(e);
		if (r)
			r->setTileFunction(std::dynamic_pointer_cast<Function>(f));
		return r != nullptr;
	}

	void setTileBuffer(std::shared_ptr<Indium::RenderCommandEncoder> e, std::shared_ptr<Indium::Buffer> b, size_t offset, size_t index) {
		if (auto r = tileEncoder(e))
			r->setTileBuffer(b, offset, index);
	}

	void setTileBytes(std::shared_ptr<Indium::RenderCommandEncoder> e, const void *bytes, size_t length, size_t index) {
		if (auto r = tileEncoder(e))
			r->setTileBytes(bytes, length, index);
	}

	void setTileTexture(std::shared_ptr<Indium::RenderCommandEncoder> e, std::shared_ptr<Indium::Texture> t, size_t index) {
		if (auto r = tileEncoder(e))
			r->setTileTexture(t, index);
	}

	void setTileSamplerState(std::shared_ptr<Indium::RenderCommandEncoder> e, std::shared_ptr<Indium::SamplerState> s, size_t index) {
		if (auto r = tileEncoder(e))
			r->setTileSamplerState(s, index);
	}

	void setTileThreadgroupMemoryLength(std::shared_ptr<Indium::RenderCommandEncoder> e, size_t length, size_t index) {
		if (auto r = tileEncoder(e))
			r->setTileThreadgroupMemoryLength(length, index);
	}

	void dispatchThreadsPerTile(std::shared_ptr<Indium::RenderCommandEncoder> e, Indium::Size tpt) {
		if (auto r = tileEncoder(e))
			r->dispatchThreadsPerTile(tpt);
	}

	void drawIndirect(std::shared_ptr<Indium::RenderCommandEncoder> e, Indium::PrimitiveType type, bool indexed, Indium::IndexType indexType,
	                  std::shared_ptr<Indium::Buffer> indexBuffer, size_t indexOffset, std::shared_ptr<Indium::Buffer> args, size_t argOff) {
		if (auto r = tileEncoder(e))
			r->drawIndirect(type, indexed, indexType, indexBuffer, indexOffset, args, argOff);
	}

	void dispatchIndirect(std::shared_ptr<Indium::ComputeCommandEncoder> e, std::shared_ptr<Indium::Buffer> args, size_t argOff, Indium::Size tpg) {
		if (auto c = dynamic_cast<ComputeEncoder *>(e.get()))
			c->dispatchIndirect(args, argOff, tpg);
	}
};
