<!-- page: group="Guide" order=5 sources=docs/specs/2026-11-23-interface-and-apps-design.md,abi/tiers.json reviewed=2026-12-12 -->
# With Astra-OS

How do the two projects fit together? The SDK keeps the list of functions, the controls and the shared parts; [Astra-OS](https://github.com/D-K-oss/Astra-OS/) builds every function on that list and imports programs at a pinned commit.

## Does your program need Astra-OS?

No. A program is finished when it works on Windows. No state of the operating system can fail its build, tests or release.

## Does your program run on it today?

Not yet. Astra-OS is building the functions programs call; [what programs need](https://github.com/D-K-oss/Astra-OS/blob/main/todo/10-platform-services/TODO-13-program-needs.md) is its list.

## Who owns what?

| Astra-OS | Astra SDK |
| --- | --- |
| Kernel, drivers and engines | The controls, in portable C |
| Every Windows function on the list | The list itself, in [tiers](site:tiers.html) |
| File types, the desktop, settings | Parts two programs need |
| Importing programs and controls | Tools that build and prove them |

## How does a program say what it needs?

Functions need no declaration: they are measured from the finished program. What imports cannot show goes into `needs` in the program's `app.json`, and becomes a section of the operating system's roadmap. The program never waits for it.

## How does a new function get on the list?

On purpose, as a change to `abi/tiers.json` in the SDK (read and validated by `tools/tiers.py` across its three record kinds: statically imported `functions`, run-time `resolved` lookups such as `dwmapi.dll:DwmSetWindowAttribute` and Tier 6 GPU's `d3d11.dll:D3D11CreateDevice` and `dxgi.dll:CreateDXGIFactory1`, and COM interface `methods`), because someone then has to build it in the operating system. Tier 0 includes the thread, SRW lock, condition variable, one-time initialisation, FLS key, system-error formatting and SEH unwind calls (`FlsAlloc`, `FlsGetValue`, `FlsSetValue`, `FormatMessageA`, `GetActiveProcessorCount`, `GetCurrentThreadId`, `InitOnceExecuteOnce`, `LocalFree`, `RaiseException`, `RtlCaptureContext`, `RtlLookupFunctionEntry`, `RtlRestoreContext`, `RtlUnwindEx`, `RtlVirtualUnwind`, `SleepConditionVariableSRW`, `SwitchToThread`, `TryAcquireSRWLockExclusive`, `WakeAllConditionVariable`, `WakeConditionVariable`) that the C++ runtime needs on top of the console base. Tier 6 (GPU) never allows static imports of `d3d11.dll` or `dxgi.dll`: the planned `gpu` part will load them at run time, requires feature level `D3D_FEATURE_LEVEL_11_0`, fixes build-time shader bytecode to `DXBC` Shader Model `5.0` (`vs_5_0` and `ps_5_0`), restricts COM `methods` to the union of the two workloads recorded in `docs/gpu-workloads.md`, and keeps a CPU path for every GPU feature. The design is in [the specification](../specs/2026-11-23-interface-and-apps-design.md).
