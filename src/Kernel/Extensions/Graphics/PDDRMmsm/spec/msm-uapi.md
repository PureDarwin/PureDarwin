msm uAPI behaviour for A306 and A690, version 1


What this is

This spec describes what userspace (Mesa's freedreno driver) needs from a kernel driver that speaks the msm DRM user interface (uAPI), the set of ioctls the Linux msm driver offers. Version 0 covered the A306. Version 1 adds the A690 in the Snapdragon 8cx Gen 3 (sc8280xp), observed on a Lenovo ThinkPad X13s.

Every fact cites its source with one of these tags:

- [UAPI] is Mesa's include/drm-uapi/msm_drm.h (MIT).
- [MESA] is Mesa's src/freedreno/drm/msm/*.c (MIT), which shows how userspace calls each ioctl.
- [OBS] is observations/msm-uapi-params.txt, from the Linux driver queried as a black box with tools/msmparams.c on the stick.
- [OBS a690] is observations/a690-msm-uapi-params.txt, from the same kind of query against Linux 7.0.14 on the X13s (run1, 19 October 2026). See a690-sc8280xp-bringup.md, section 8.
- [OBS v3] is observations/a690-v3-pgtable.txt, from tools/a690-capture/v3-capture.c against Linux 7.0.14 on the X13s (8 December 2026).
- [OBS turnip <run>] is observations/a690-turnip-uapi.txt, the summary of a black-box ioctl capture of Mesa's Turnip Vulkan driver on the same X13s and kernel (6 December 2026), made with tools/turnip-uapi. <run> names a run in that capture. The raw traces stay outside the tree in turnip-run3, whose MANIFEST.sha256 has SHA-256 fa8eaaa7d9905f0f3cf36e5255b0ff79c7e537de68539237c18aa8d5dd3e0f9d.


Identity [OBS]

What the Linux driver answers to each query:

    DRM version                 1.10.0, name "msm", description "MSM Snapdragon DRM"
    GPU_ID                      307
    CHIP_ID                     0x03000600
    GMEM_SIZE                   0x20000 (128 KB)
    GMEM_BASE                   0x100000
    MAX_FREQ                    400000000
    PRIORITIES (= NR_RINGS)     3
    PP_PGTABLE                  0
    FAULTS                      0
    SUSPENDS                    1
    TIMESTAMP, VA_START, VA_SIZE, UCHE_TRAP_BASE, ...   EINVAL on this GPU

A PureDarwin driver may report version 1.5, which covers softpin and robustness [MESA FD_VERSION_*], and PRIORITIES 1, because Mesa clamps the queue priority to PRIORITIES - 1 [MESA msm_pipe.c]. With binary syncobjs it reports 1.6: Turnip refuses any msm driver below 1.6 ('Version 1.6 added SYNCOBJ support', tu_knl_drm_msm.cc), and in the gallium driver no check falls between 5 and 7. 1.7 adds only the SUSPENDS parameter. 1.8 promises cached-coherent buffers (FD_VERSION_CACHED_COHERENT), which Turnip then uses, so a driver without them must stay below 8.


Identity, A690 [OBS a690]

The same queries against the A690. Most of the parameters that return EINVAL on the A306 have values here.

    DRM version                 1.13.0, name "msm", description "MSM Snapdragon DRM"
    GPU_ID                      0 (the kernel reports none; see below)
    CHIP_ID                     0xffff06090000
    GMEM_SIZE                   0x400000 (4 MB)
    GMEM_BASE                   0
    MAX_FREQ                    690000000
    TIMESTAMP                   a counter value (0x1de3b when read), not EINVAL
    PRIORITIES (= NR_RINGS)     3
    PP_PGTABLE                  0
    FAULTS                      0
    SUSPENDS                    1
    VA_START                    0x100000000
    VA_SIZE                     0xffff00000000 (so the user range ends at 2^48)
    HIGHEST_BANK_BIT            16
    RAYTRACING                  0
    UBWC_SWIZZLE                6
    MACROTILE_MODE              1
    UCHE_TRAP_BASE              0x1fffffffff000
    HAS_PRR                     1
    SYSPROF, COMM, CMDLINE      EINVAL (write-only parameters)

PDDRMmsm answers TIMESTAMP on a6xx from CP_ALWAYS_ON_COUNTER, a 64-bit register at word 0x0980 [XML a6xx.xml]. It is the counter whose registers the command processor copies to memory for timestamps [A690 section 4]. The a3xx code has no counter for it, so TIMESTAMP stays EINVAL on the A306.

GPU_ID 0 is deliberate on this chip: Mesa then matches the device by CHIP_ID. A CHIP_ID whose bits 47:32 are 0xffff matches the device table entry for FD690 whatever the fuse bits say, and Mesa derives the GPU id 690 from the core, major and minor bytes when it needs a number (a690-sc8280xp-bringup.md, section 1, from Mesa's device table). Under Linux, Mesa 26.0.8 reported the renderer "FD690" with these values. A PureDarwin driver for this chip should report the same GPU_ID and CHIP_ID rather than inventing 690.

Buffers on the A690: GEM_INFO with MSM_INFO_GET_IOVA handed out 0x100000000, 0x100001000 and 0x100003000 for 4, 8 and 16 KB buffers. These are the first addresses of the VA_START range, page granular. Submit queues at priorities 0, 1 and 2 are accepted (ids 1 to 3), and priority 3 returns EINVAL, which agrees with PRIORITIES 3.


Buffers [OBS, MESA]

- GEM_NEW sizes are page aligned. For this GPU, Mesa passes MSM_BO_WC (0x20000) in the flags.
- GEM_INFO with MSM_INFO_GET_IOVA returns a GPU virtual address. Linux handed out 0x01009000, 0x0100a000 and 0x0100c000 for 4, 8 and 16 KB buffers, so addresses are page granular and low in the 4 GB space.
- GEM_INFO with MSM_INFO_GET_OFFSET returns the mmap offset. On Linux that is 0x100000000 plus a page index.
- SET_NAME and GET_NAME carry a debug name. SET_METADATA and GET_METADATA may fail, and Mesa only warns when they do.


Submission [MESA msm_ringbuffer_sp.c]

GEM_SUBMIT is used with softpin (userspace picks the GPU addresses). Its fields are:

- flags is MSM_PIPE_3D0 (0x10), plus optional fence fd bits, and queueid names the queue.
- Each entry of bos[] is { flags READ/WRITE/DUMP, handle, presumed 0 }.
- Each entry of cmds[] is { type MSM_SUBMIT_CMD_BUF, submit_idx (an index into bos), submit_offset (in bytes), size (in bytes), nr_relocs 0 }.

The kernel executes each command buffer as an indirect buffer at the buffer's GPU address plus the offset, size/4 dwords long. It then signals a fence and returns its sequence number in req.fence. WAIT_FENCE waits for a sequence number on a queue. GEM_CPU_PREP waits for a buffer's last use, and with MSM_PREP_NOSYNC it reports busy instead of waiting.


Turnip (Vulkan) on the A690 [OBS turnip]

Captured with Mesa 26.0.8 (Ubuntu's mesa-vulkan-drivers) and Mesa 26.1.6 (the release PureDarwin builds, Turnip only, from the release tarball), both on Linux 7.0.14-a690obs. The workloads were vulkaninfo, and src/Tools/pdvktri drawing one offscreen triangle with a copy readback and with a linear-image readback. The two Mesa versions made the same calls with the same results in every run, so the text below covers both.

Parameters. Turnip asks for everything the gallium driver asks except MAX_FREQ and TIMESTAMP, plus six that gallium does not ask for: VA_START, HIGHEST_BANK_BIT, UBWC_SWIZZLE, MACROTILE_MODE, HAS_PRR (Linux answers 1) and RAYTRACING (Linux answers 0). PDDRMmsm answers all of them except HAS_PRR and RAYTRACING. Turnip carries on when those two return EINVAL [OBS turnip fake-pdmin].

What Turnip uses when the kernel offers everything (the Linux msm driver):

- VM_BIND. Turnip sets EN_VM_BIND to 1 before anything else, makes a submit queue with MSM_SUBMITQUEUE_VM_BIND, and maps and unmaps every buffer with MSM_VM_BIND. Commands are submitted by GPU address (cmd iova), with no bo table.
- Submit queues. It first asks for a queue with MSM_SUBMITQUEUE_ALLOW_PREEMPT at priority 0, which Linux refuses with EINVAL on this GPU. It then makes ordinary queues at priority 2 and the VM_BIND queue.
- Submits. Every submit has the flags FENCE_FD_IN | SYNCOBJ_OUT and two out syncobjs (stride 16), one of them at timeline point 1.
- Generic DRM. It checks DRM_CAP_SYNCOBJ_TIMELINE (Linux answers 1) and uses SYNCOBJ_CREATE, SYNCOBJ_DESTROY and SYNCOBJ_WAIT. It calls no prime, sync file or timeline ioctl in these workloads. vulkaninfo also tries AUTH_MAGIC on the primary node, which fails with EACCES and does no harm.

What Turnip needs. Each feature was hidden in turn with tools/turnip-uapi/msmtrace.c, which answers the way a kernel without that feature answers (EOPNOTSUPP for syncobj ioctls, a 0 capability, EINVAL for a refused flag, parameter or ioctl):

    hidden                              result                         [OBS turnip run]
    syncobjs                            vkCreateDevice fails           fake-syncobj
                                        ("submitqueue create failed")
    timeline syncobjs                   vkQueueSubmit fails             fake-timeline
    fence fds                           vkQueueSubmit fails             fake-fencefd
    FENCE_SN_IN                         works (never used)              fake-fencesn
    VM_BIND                             works, falls back (below)       fake-vmbind
    PRIORITIES 1                        works                           fake-prio1
    PDDRMmsm today                      vkCreateDevice fails on         fake-pd
                                        MSM_INFO_SET_IOVA
    PDDRMmsm plus syncobjs, timelines   same failure                    fake-pdv2
      and fence fds
    that plus MSM_INFO_SET_IOVA         works                           fake-pdv3
    PDDRMmsm plus binary syncobjs and   works                           fake-pdmin
      MSM_INFO_SET_IOVA only

Timelines and fence fds are needed only on the VM_BIND path. Without VM_BIND, Turnip takes the older path:

- each buffer gets an address picked by Turnip and given to the kernel with GEM_INFO MSM_INFO_SET_IOVA;
- each submit has a bo table, flags NO_IMPLICIT | SYNCOBJ_OUT, one binary out syncobj and no fence fd.

With only binary syncobjs and SET_IOVA added to PDDRMmsm's current answers, Turnip 26.1.6 still advertises Vulkan 1.3.354, timelineSemaphore, VK_KHR_timeline_semaphore, VK_KHR_external_semaphore_fd and VK_KHR_external_fence_fd. The only features it drops are sparseBinding, sparseResidencyBuffer, sparseResidencyAliased and shaderResourceResidency, which depend on VM_BIND [OBS turnip features-none against features-pdmin, raw files in turnip-run3].

GPU addresses on the SET_IOVA path. Turnip picks its own addresses from VA_START upward in every process. The first buffer of every Turnip process went to 0x100000000, which is also the first address the kernel hands the gallium driver through MSM_INFO_GET_IOVA [OBS turnip fake-pdv3, gallium.gl]. Linux gives each process its own GPU page table (a690-sc8280xp-bringup.md 4.5, CP_SMMU_TABLE_UPDATE on every submission), so the addresses do not collide there. In one shared page table, as PDDRMmsm has today, two processes would map different buffers at the same address. This is inferred from the addresses, not observed on PureDarwin.

MSM_INFO_SET_IOVA, as Linux 7.0.14 answers it on the A690 [OBS v3]. Each open of the node is its own GPU address space, even within one process. The address must be 4 KiB aligned, and the whole buffer, rounded up to 4 KiB, must lie in VA_START .. VA_START + VA_SIZE. A buffer may not overlap another buffer's range in the same space. All of these fail with ENOSPC.

- The same address again: 0.
- Another address on a buffer that has one, whether set or picked by GET_IOVA: EBUSY. Linux also drops the old mapping on this path and prints a kernel WARN, which is a bug, not a rule.
- Address 0 clears a buffer's address and frees it (0). On a buffer without one, 0 does nothing (0).
- Closing a buffer frees its address. GET_IOVA after SET_IOVA answers the set address.
- An imported dma-buf takes its own address in the importer, independent of the exporter's.

Two processes with different buffers at the same addresses each read back only their own data. Linux switched tables in the ring with CP_SMMU_TABLE_UPDATE before a submission from a different context, with ASID 0 for all [OBS v3, a690-sc8280xp-bringup.md 4.5a].

UBWC readback on Linux. With UBWC on (the default) and the triangle drawn in sysmem mode, the copy readback comes back corrupted on both Mesa versions: 1995 covered pixels instead of 1352, with block-shaped garbage. It reads back correctly with TU_DEBUG=noubwc, with TU_DEBUG=gmem, or through a linear image. Lavapipe on the same machine matches the reference [OBS turnip tri-copy, tri-copy.sysmem, tri-copy.noubwc, tri-copy.gmem, tri-linear]. The UBWC parameters PDDRMmsm reports (UBWC_SWIZZLE 6, MACROTILE_MODE 1, HIGHEST_BANK_BIT 16) are the Linux answers, so PureDarwin should expect the same behaviour until this is explained. No GPU, SMMU or hang messages appeared in the kernel log during any run.
