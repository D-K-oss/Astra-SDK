# GPU Tier Workloads

Tier 6 (`GPU`) in `abi/tiers.json` lists only the Direct3D 11 and DXGI COM methods required by two concrete workloads and nothing more. Both workloads require feature level `D3D_FEATURE_LEVEL_11_0` (`0xb000`).

## Shader bytecode format and build-time compiler

Shaders are compiled at build time into `DXBC` (`dxbc-tpf` container) at Shader Model `5.0`, supporting the vertex and pixel profiles `vs_5_0` and `ps_5_0`. No HLSL compiler runs on the user's machine; Astra-OS loads only `DXBC` Shader Model `5.0` bytecode. Programs compile `.hlsl` sources through `astra_add_shader` in `cmake/AstraSDK.cmake`, which invokes `tools/shaders.py` with the pinned WineHQ `vkd3d` (`2.2`) compiler source in `toolchain.json`, validates the container, executable chunk, shader model, profile, and DXBC checksum against `abi/tiers.json`, and emits a deterministic C byte array compiled into the target and recorded in `build/objects.json`.

## Boundary with Direct2D and DirectComposition

At pinned commit `e4cb80a4251714159058d1603ebef0c18ef3c274`, Recto's existing Windows presenter plan creates a composition swap chain via `IDXGIFactory2::CreateSwapChainForComposition` (`todo/02-viewer/TODO-02-document-view.md:110`), applies `IDXGISwapChain2::SetMatrixTransform` for DPI scaling (`todo/02-viewer/TODO-02-document-view.md:140`), wraps uploaded `ID3D11Texture2D` page tiles with `ID2D1DeviceContext::CreateBitmapFromDxgiSurface` and draws them with `ID2D1DeviceContext::DrawBitmap` (`todo/02-viewer/TODO-02-document-view.md:163`), and commits a DirectComposition visual on the UI thread (`docs/specs/2026-10-22-recto-ui-toolkit-design.md:58`). Under the SDK platform design (`docs/specs/2026-11-27-sdk-as-platform-design.md:90` and Recto `todo/00-workspace/TODO-06-astra-sdk-platform.md` §7 to §9), Astra SDK's `draw`, `window`, and `gpu` parts replace Direct2D and DirectComposition: controls stay on the CPU `draw` part, `gpu` creates a flip-model HWND swap chain via `IDXGIFactory2::CreateSwapChainForHwnd` on the Per-Monitor V2 DPI-aware `astra_window` and resizes it to exact native physical client pixels via `ResizeBuffers` (so composition-only `CreateSwapChainForComposition` and `IDXGISwapChain2::SetMatrixTransform` are neither needed nor valid on an HWND swap chain), and cached `ID3D11Texture2D` page tiles are drawn through the shared Direct3D 11 textured-quad pipeline below. Tier 6 therefore contains no Direct2D, DirectComposition, or `IDXGISwapChain2` interfaces.

## Workload 1: Recto page tiles

Pinned repository: `D-K-oss/Recto` at commit `e4cb80a4251714159058d1603ebef0c18ef3c274`. At this commit, `src/services/presentation.*` and `src/services/tile_cache.*` are specified in Recto's committed plan and TODO files rather than compiled C++ yet; each row below cites the exact file and line at `e4cb80a4251714159058d1603ebef0c18ef3c274` for direct Direct3D 11 and DXGI operations (tile drawing uses the shared textured-quad pipeline in the next section).

| Interface | Method | Source | Why |
| --- | --- | --- | --- |
| ID3D11Device | CreateRenderTargetView | todo/02-viewer/TODO-02-document-view.md:109 | Swap chain backbuffer target |
| ID3D11Device | CreateTexture2D | docs/plans/2026-10-13-recto-foundation.md:337 | Worker BGRA tile upload |
| ID3D11Device | GetDeviceRemovedReason | todo/02-viewer/TODO-02-document-view.md:93 | Detect GPU device loss |
| ID3D11Device | QueryInterface | todo/02-viewer/TODO-02-document-view.md:106 | Obtain IDXGIDevice |
| ID3D11Device | Release | todo/02-viewer/TODO-02-document-view.md:106 | Zero-leak shutdown |
| ID3D11DeviceContext | ClearState | todo/02-viewer/TODO-02-document-view.md:140 | Unbind before resize |
| ID3D11DeviceContext | Release | todo/02-viewer/TODO-02-document-view.md:106 | Zero-leak shutdown |
| ID3D11RenderTargetView | Release | todo/02-viewer/TODO-02-document-view.md:140 | Release RTV before resize |
| ID3D11Texture2D | Release | docs/plans/2026-10-13-recto-foundation.md:345 | Evict cached tile texture |
| IDXGIDevice | GetAdapter | todo/02-viewer/TODO-02-document-view.md:106 | Derive IDXGIAdapter |
| IDXGIDevice | Release | todo/02-viewer/TODO-02-document-view.md:106 | Zero-leak shutdown |
| IDXGIAdapter | GetParent | todo/02-viewer/TODO-02-document-view.md:106 | Derive IDXGIFactory2 |
| IDXGIAdapter | Release | todo/02-viewer/TODO-02-document-view.md:106 | Zero-leak shutdown |
| IDXGIFactory2 | CreateSwapChainForHwnd | todo/02-viewer/TODO-02-document-view.md:110 | SDK HWND flip swap chain |
| IDXGIFactory2 | MakeWindowAssociation | todo/02-viewer/TODO-02-document-view.md:110 | Disable Alt+Enter hijack |
| IDXGIFactory2 | Release | todo/02-viewer/TODO-02-document-view.md:106 | Zero-leak shutdown |
| IDXGISwapChain1 | GetBuffer | todo/02-viewer/TODO-02-document-view.md:110 | Acquire backbuffer texture |
| IDXGISwapChain1 | Present | docs/reference-machines.md:36 | Vsync frame presentation |
| IDXGISwapChain1 | ResizeBuffers | todo/02-viewer/TODO-02-document-view.md:140 | Resize to native pixels |
| IDXGISwapChain1 | Release | todo/02-viewer/TODO-02-document-view.md:106 | Zero-leak shutdown |

## Shared textured-quad pipeline (Recto tiles and layered canvas)

Both workloads draw uploaded `ID3D11Texture2D` surfaces onto the `astra_window` swap chain through the SDK's `gpu` textured-quad pipeline (replacing Direct2D `DrawBitmap` for Recto's page tiles and compositing layers for the layered canvas sample). Removing any method below breaks both workloads.

| Interface | Method | Source | Why |
| --- | --- | --- | --- |
| ID3D11Device | CreateBlendState | src/gpu/resources.c (TODO-03-gpu.md:182) | Alpha-blend tiles/layers |
| ID3D11Device | CreateBuffer | src/gpu/resources.c (TODO-03-gpu.md:180) | Vertex/index/const buffers |
| ID3D11Device | CreateInputLayout | src/gpu/resources.c (TODO-03-gpu.md:181) | Quad vertex input layout |
| ID3D11Device | CreatePixelShader | src/gpu/resources.c (TODO-03-gpu.md:181) | Load compiled PS bytecode |
| ID3D11Device | CreateRasterizerState | src/gpu/resources.c (TODO-03-gpu.md:182) | Scissor-clipped quad state |
| ID3D11Device | CreateSamplerState | src/gpu/resources.c (TODO-03-gpu.md:182) | Bilinear tile/layer filter |
| ID3D11Device | CreateShaderResourceView | src/gpu/resources.c (TODO-03-gpu.md:180) | Sample 2D tile/layer tex |
| ID3D11Device | CreateVertexShader | src/gpu/resources.c (TODO-03-gpu.md:181) | Load compiled VS bytecode |
| ID3D11DeviceContext | ClearRenderTargetView | src/gpu/draw.c (TODO-03-gpu.md:179) | Clear window/layer canvas |
| ID3D11DeviceContext | DrawIndexed | src/gpu/draw.c (TODO-03-gpu.md:182) | Draw indexed tile/layer |
| ID3D11DeviceContext | IASetIndexBuffer | src/gpu/draw.c (TODO-03-gpu.md:180) | Bind quad index buffer |
| ID3D11DeviceContext | IASetInputLayout | src/gpu/draw.c (TODO-03-gpu.md:182) | Bind quad input layout |
| ID3D11DeviceContext | IASetPrimitiveTopology | src/gpu/draw.c (TODO-03-gpu.md:182) | Select triangle list |
| ID3D11DeviceContext | IASetVertexBuffers | src/gpu/draw.c (TODO-03-gpu.md:180) | Bind quad vertex buffer |
| ID3D11DeviceContext | OMSetBlendState | src/gpu/draw.c (TODO-03-gpu.md:182) | Set alpha blend state |
| ID3D11DeviceContext | OMSetRenderTargets | src/gpu/draw.c (TODO-03-gpu.md:179) | Bind canvas render target |
| ID3D11DeviceContext | PSSetConstantBuffers | src/gpu/draw.c (TODO-03-gpu.md:180) | Pass opacity/tint params |
| ID3D11DeviceContext | PSSetSamplers | src/gpu/draw.c (TODO-03-gpu.md:182) | Bind texture sampler |
| ID3D11DeviceContext | PSSetShader | src/gpu/draw.c (TODO-03-gpu.md:181) | Bind pixel shader |
| ID3D11DeviceContext | PSSetShaderResources | src/gpu/draw.c (TODO-03-gpu.md:182) | Bind tile/layer SRV |
| ID3D11DeviceContext | RSSetScissorRects | src/gpu/draw.c (TODO-03-gpu.md:182) | Clip to viewport/dirty rect |
| ID3D11DeviceContext | RSSetState | src/gpu/draw.c (TODO-03-gpu.md:182) | Bind rasterizer state |
| ID3D11DeviceContext | RSSetViewports | src/gpu/draw.c (TODO-03-gpu.md:183) | Set physical pixel viewport |
| ID3D11DeviceContext | UpdateSubresource | src/gpu/resources.c (TODO-03-gpu.md:180) | Upload buffer/texture data |
| ID3D11DeviceContext | VSSetConstantBuffers | src/gpu/draw.c (TODO-03-gpu.md:180) | Pass quad transform matrix |
| ID3D11DeviceContext | VSSetShader | src/gpu/draw.c (TODO-03-gpu.md:181) | Bind vertex shader |
| ID3D11BlendState | Release | src/gpu/resources.c (TODO-03-gpu.md:203) | Release blend state |
| ID3D11Buffer | Release | src/gpu/resources.c (TODO-03-gpu.md:203) | Release GPU buffer |
| ID3D11InputLayout | Release | src/gpu/resources.c (TODO-03-gpu.md:203) | Release input layout |
| ID3D11PixelShader | Release | src/gpu/resources.c (TODO-03-gpu.md:203) | Release pixel shader |
| ID3D11RasterizerState | Release | src/gpu/resources.c (TODO-03-gpu.md:203) | Release rasterizer state |
| ID3D11SamplerState | Release | src/gpu/resources.c (TODO-03-gpu.md:203) | Release sampler state |
| ID3D11ShaderResourceView | Release | src/gpu/resources.c (TODO-03-gpu.md:203) | Release texture SRV |
| ID3D11VertexShader | Release | src/gpu/resources.c (TODO-03-gpu.md:203) | Release vertex shader |

## Workload 2: Layered canvas sample

Target sample: `samples/gpu/main.c` and the Windows half of `gpu` (`src/gpu/device.c`, `src/gpu/resources.c`, `src/gpu/draw.c`), shaped like Isotone's layered canvas (`docs/specs/2026-11-27-sdk-as-platform-design.md:89` and `todo/09-platform/TODO-03-gpu.md` §6 to §10). §9 reconciles both this table and the shared textured-quad pipeline table against the compiled sample and backend.

| Interface | Method | Source | Why |
| --- | --- | --- | --- |
| ID3D11Device | CreateRenderTargetView | src/gpu/device.c (TODO-03-gpu.md:179) | Backbuffer and layer RTV |
| ID3D11Device | CreateTexture2D | src/gpu/resources.c (TODO-03-gpu.md:180) | Layer and staging textures |
| ID3D11Device | GetDeviceRemovedReason | src/gpu/device.c (TODO-03-gpu.md:201) | Map loss to ASTRA_GPU_LOST |
| ID3D11Device | QueryInterface | src/gpu/device.c (TODO-03-gpu.md:179) | Obtain IDXGIDevice |
| ID3D11Device | Release | src/gpu/device.c (TODO-03-gpu.md:203) | Cleanup on recreate/close |
| ID3D11DeviceContext | ClearState | src/gpu/device.c (TODO-03-gpu.md:183) | Unbind before ResizeBuffers |
| ID3D11DeviceContext | CopyResource | src/gpu/draw.c (TODO-03-gpu.md:179) | Copy frame to staging tex |
| ID3D11DeviceContext | Map | src/gpu/resources.c (TODO-03-gpu.md:180) | Read back staging pixels |
| ID3D11DeviceContext | Unmap | src/gpu/resources.c (TODO-03-gpu.md:180) | End staging texture map |
| ID3D11DeviceContext | Release | src/gpu/device.c (TODO-03-gpu.md:203) | Cleanup on recreate/close |
| ID3D11RenderTargetView | Release | src/gpu/device.c (TODO-03-gpu.md:183) | Release RTV on resize |
| ID3D11Texture2D | Release | src/gpu/resources.c (TODO-03-gpu.md:203) | Release 2D texture |
| IDXGIDevice | GetAdapter | src/gpu/device.c (TODO-03-gpu.md:179) | Derive IDXGIAdapter |
| IDXGIDevice | Release | src/gpu/device.c (TODO-03-gpu.md:179) | Release DXGI device |
| IDXGIAdapter | GetParent | src/gpu/device.c (TODO-03-gpu.md:179) | Derive IDXGIFactory2 |
| IDXGIAdapter | Release | src/gpu/device.c (TODO-03-gpu.md:179) | Release DXGI adapter |
| IDXGIFactory2 | CreateSwapChainForHwnd | src/gpu/device.c (TODO-03-gpu.md:179) | Create window swap chain |
| IDXGIFactory2 | MakeWindowAssociation | src/gpu/device.c (TODO-03-gpu.md:179) | Disable Alt+Enter hijack |
| IDXGIFactory2 | Release | src/gpu/device.c (TODO-03-gpu.md:179) | Release DXGI factory |
| IDXGISwapChain1 | GetBuffer | src/gpu/device.c (TODO-03-gpu.md:179) | Acquire backbuffer texture |
| IDXGISwapChain1 | Present | src/gpu/draw.c (TODO-03-gpu.md:182) | Present canvas frame |
| IDXGISwapChain1 | ResizeBuffers | src/gpu/device.c (TODO-03-gpu.md:183) | Resize swap chain |
| IDXGISwapChain1 | Release | src/gpu/device.c (TODO-03-gpu.md:203) | Release swap chain |
