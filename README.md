# Cornell Vulkan 1.1 (Adreno 613 Wave64)

Pure Vulkan 1.1.128 Compute Path Tracer for Android (`arm64-v8a`) featuring:
- **Stage 0:** Blue-noise Owen-Sobol + Solid-Angle / `LightCDF` NEE + Wave64 ReSTIR DI/GI
- **Stage 1:** Global Gradient-Domain Factorised Bouncy Particle Sampler (GD-FBPS) + Worklist Compaction
- **Stage 2A/2B:** Levenberg–Marquardt Damped Half-Vector Manifold FBPS + 64 KB Spatial-Octahedral Guided Local FBPS
- **Stage 3:** Rejection-Free Equal-Energy FBPS-ERPT + Wave64 Rao-Blackwellized Discontinuity Smoothing
- **Stage 4:** Jacobi-Preconditioned Screened Poisson Solver (`TwoSum` emulated FP64)
- **UI:** Pure `#000000` OLED Monospace Jetpack Compose HUD with live `< 16 ms` orbit preview, `LOG` Console, `.glb`/`.obj` import, and lossless PNG export.

## Build & Install (Zero Local Android Studio)

1. Create a new GitHub repository and push this `cornell-vulkan-android/` folder to `main`.
2. Open the **Actions** tab on GitHub — the workflow automatically validates all `.comp` shaders with `spirv-val`, runs the C++20 `std430`/SBVH unit tests, and builds `cornell-vulkan-v1.apk` + `app-debug.apk`.
3. Download the `cornell-vulkan-v1-apk` artifact and install on your phone:
   ```bash
   adb install -r cornell-vulkan-v1.apk
   ```
