# AMD FidelityFX

- `include`, `src`, `shaders`: the FSR 2 and FSR 3.1 upscalers and the Vulkan backend of AMD's FidelityFX SDK 1.1.4 (MIT licence, `LICENSE.txt`),
  the last version with the Vulkan sources. https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK
- `api24`: the public headers of SDK 2.4.0 that `runtime/up_fsr4.cpp` needs to call AMD's finished FSR 4 file (MIT licence, in each file). The file itself is
  not in this project.
- `ffx_port.h`, `ffx_spv.h`: written for this project (`scripts/gen_ffx_shaders.py` makes the second from `shaders`).

Changed in AMD's files, each marked "changed for this project": `host/ffx_types.h` (the context size can be set from outside),
`backends/vk/ffx_vk.cpp` (an alignment that the memory does not have).
