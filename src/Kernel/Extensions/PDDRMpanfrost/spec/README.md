# PDDRMpanfrost

A clean-room driver for the Mali-G31 (Bifrost) in the Allwinner H616/H618, speaking the
panfrost uapi so Mesa's panfrost driver runs on it unchanged.

Sources, and nothing else:

- the uapi: include/uapi/drm/panfrost_drm.h, MIT, copied from Mesa 26.1.6
- register offsets and values: a dump of the board running mainline Linux with the gpu in
  use, in observations/h618-gpu.txt. Every offset in pd_pan.h reads back there with the
  value the feature words name (AS_PRESENT 0xff, JS_PRESENT 0x7, the *_PRESENT and *_READY
  words 0x1)
- the soc side (pll-gpu, gpu clock, bus gate and reset, the ppu domain): the same dump and
  the H616 user manual

No GPL source (the Linux panfrost driver, Arm's kbase, the vendor kernel) is read.

State: probe, power, identification, every GET_PARAM Mesa asks for, buffers with gpu
addresses and mmap, page tables in one address space shared by all clients, and job chains
submitted and polled one at a time (observations/h618-gpu-job.txt, h618-gpu-mmu.txt). Not yet:
interrupts, an address space per client, growing a heap on a fault (heaps are mapped whole). The ppu domain is checked, not switched, since U-Boot leaves it on. The word after
its control (prcm 0x254) is cleared: U-Boot leaves it at 1, which stalls gpu register reads
(see observations/h618-gpu.txt). panfrostprobe checks the node from the console.
