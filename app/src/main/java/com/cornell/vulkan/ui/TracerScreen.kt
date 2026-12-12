package com.cornell.vulkan.ui

import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView
import com.cornell.vulkan.EngineBridge
import kotlin.math.abs

@Composable
fun TracerScreen(
    params: RenderParams,
    onParamsChange: (RenderParams) -> Unit,
    onExportPNG: () -> Unit,
    onImportMesh: () -> Unit,
    onExportScene: () -> Unit,
    onExportLog: (String) -> Unit
) {
    val status by EngineBridge.status.collectAsState()
    val logs by EngineBridge.logs.collectAsState()
    val clipboard = LocalClipboardManager.current

    var selectedTab by remember { mutableIntStateOf(0) }
    var showConsole by remember { mutableStateOf(false) }
    var logFilter by remember { mutableStateOf("ALL") }
    var glassIor by remember { mutableFloatStateOf(2.0f) }
    var goldRough by remember { mutableFloatStateOf(0.50f) }
    val currentParams by rememberUpdatedState(params)
    val currentOnParamsChange by rememberUpdatedState(onParamsChange)

    Column(
        modifier = Modifier
            .fillMaxSize()
            .background(OledColors.Black)
            .windowInsetsPadding(WindowInsets.systemBars)
            .windowInsetsPadding(WindowInsets.displayCutout)
            .padding(horizontal = 8.dp, vertical = 4.dp)
    ) {
        // 1:1 Vulkan SurfaceView Viewport
        Box(
            modifier = Modifier
                .fillMaxWidth()
                .aspectRatio(1f)
                .border(1.dp, OledColors.Border)
                .background(OledColors.Black)
        ) {
            var lastX by remember { mutableFloatStateOf(0f) }
            var lastY by remember { mutableFloatStateOf(0f) }
            var movedDist by remember { mutableFloatStateOf(0f) }

            AndroidView(
                modifier = Modifier.fillMaxSize(),
                factory = { ctx ->
                    SurfaceView(ctx).apply {
                        holder.addCallback(object : SurfaceHolder.Callback {
                            override fun surfaceCreated(h: SurfaceHolder) {
                                EngineBridge.nativeOnSurfaceCreated(h.surface)
                                EngineBridge.preview(currentParams)
                            }
                            override fun surfaceChanged(h: SurfaceHolder, f: Int, w: Int, ht: Int) {
                                EngineBridge.nativeOnSurfaceChanged(w, ht)
                            }
                            override fun surfaceDestroyed(h: SurfaceHolder) {
                                EngineBridge.nativeOnSurfaceDestroyed()
                            }
                        })
                        setOnTouchListener { v, ev ->
                            when (ev.actionMasked) {
                                MotionEvent.ACTION_DOWN -> {
                                    lastX = ev.x
                                    lastY = ev.y
                                    movedDist = 0f
                                }
                                MotionEvent.ACTION_MOVE -> {
                                    val dx = ev.x - lastX
                                    val dy = ev.y - lastY
                                    movedDist += abs(dx) + abs(dy)
                                    lastX = ev.x
                                    lastY = ev.y
                                    val p = currentParams
                                    val next = p.copy(
                                        rotY = p.rotY + dx * 0.25f,
                                        rotX = (p.rotX + dy * 0.25f).coerceIn(-85f, 85f)
                                    )
                                    currentOnParamsChange(next)
                                    EngineBridge.preview(next)
                                }
                                MotionEvent.ACTION_UP -> {
                                    if (movedDist < 12f) {
                                        EngineBridge.nativeInspectPixel(ev.x.toInt(), ev.y.toInt(), v.width, v.height)
                                        EngineBridge.refreshTelemetry()
                                    }
                                }
                            }
                            true
                        }
                    }
                }
            )
            Text(
                text = "${status.text} | ${String.format("%.1f", status.gpuMs)} ms | 0x${status.hash}",
                color = if (status.isRendering) OledColors.AccentGreen else OledColors.TextMuted,
                fontSize = 10.sp,
                modifier = Modifier
                    .align(Alignment.BottomStart)
                    .background(OledColors.Black.copy(alpha = 0.78f))
                    .padding(horizontal = 6.dp, vertical = 2.dp)
            )
        }

        if (status.isRendering) {
            LinearProgressIndicator(
                progress = { status.progress.coerceIn(0f, 1f) },
                modifier = Modifier
                    .fillMaxWidth()
                    .height(2.dp),
                color = OledColors.AccentGreen,
                trackColor = OledColors.Surface
            )
        }

        Spacer(Modifier.height(4.dp))

        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(4.dp)
        ) {
            ActionBtn(
                label = if (status.isRendering) "CANCEL" else "RENDER",
                accent = !status.isRendering,
                danger = status.isRendering,
                modifier = Modifier.weight(1.2f)
            ) {
                if (status.isRendering) EngineBridge.nativeCancel()
                else EngineBridge.startRender(params, false)
            }
            ActionBtn("REFINE+1", modifier = Modifier.weight(1f)) {
                if (!status.isRendering) EngineBridge.startRender(params, true)
            }
            ActionBtn("PNG", modifier = Modifier.weight(0.75f)) { onExportPNG() }
            ActionBtn("IMPORT", modifier = Modifier.weight(0.85f)) { onImportMesh() }
            ActionBtn("OBJ", modifier = Modifier.weight(0.7f)) { onExportScene() }
            ActionBtn(
                label = if (showConsole) "UI" else "LOG",
                accent = showConsole,
                modifier = Modifier.weight(0.7f)
            ) { showConsole = !showConsole }
        }

        Spacer(Modifier.height(4.dp))

        if (showConsole) {
            ConsolePanel(
                logs = logs,
                filter = logFilter,
                onFilterChange = { logFilter = it },
                onCopy = { clipboard.setText(AnnotatedString(logs)) },
                onExport = { onExportLog(logs) },
                onClear = {
                    EngineBridge.nativeClearLogs()
                    EngineBridge.refreshTelemetry()
                },
                modifier = Modifier.weight(1f)
            )
        } else {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(4.dp)
            ) {
                ActionBtn("FAST 128", modifier = Modifier.weight(1f)) {
                    val p = RenderParams.fast128()
                    onParamsChange(p)
                    EngineBridge.preview(p)
                }
                ActionBtn("BALANCED 256", modifier = Modifier.weight(1f)) {
                    val p = RenderParams.balanced256()
                    onParamsChange(p)
                    EngineBridge.preview(p)
                }
                ActionBtn("CAUSTIC 512", modifier = Modifier.weight(1f)) {
                    val p = RenderParams.caustic512()
                    onParamsChange(p)
                    EngineBridge.preview(p)
                }
            }

            Spacer(Modifier.height(4.dp))

            val tabs = listOf("SCENE/CAM", "STAGE 0-1", "STAGE 2-3", "STAGE 4/DBG")
            Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                tabs.forEachIndexed { idx, title ->
                    ActionBtn(title, accent = selectedTab == idx, modifier = Modifier.weight(1f)) {
                        selectedTab = idx
                    }
                }
            }

            Spacer(Modifier.height(4.dp))

            Column(
                modifier = Modifier
                    .weight(1f)
                    .fillMaxWidth()
                    .border(1.dp, OledColors.Border)
                    .background(OledColors.Surface)
                    .verticalScroll(rememberScrollState())
                    .padding(8.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp)
            ) {
                when (selectedTab) {
                    0 -> {
                        SliderRow("Resolution", params.res.toFloat(), 16f, 1024f, "${params.res}px") {
                            onParamsChange(params.copy(res = (it.toInt() / 8) * 8))
                        }
                        SliderRow("Cam X", params.camX, -2f, 2f, String.format("%.2f", params.camX)) {
                            val next = params.copy(camX = it)
                            onParamsChange(next)
                            EngineBridge.preview(next)
                        }
                        SliderRow("Cam Y", params.camY, -2f, 2f, String.format("%.2f", params.camY)) {
                            val next = params.copy(camY = it)
                            onParamsChange(next)
                            EngineBridge.preview(next)
                        }
                        SliderRow("Cam Z", params.camZ, 0.5f, 6f, String.format("%.2f", params.camZ)) {
                            val next = params.copy(camZ = it)
                            onParamsChange(next)
                            EngineBridge.preview(next)
                        }
                        SliderRow("FOV", params.fovDeg, 20f, 100f, "${params.fovDeg.toInt()}°") {
                            val next = params.copy(fovDeg = it)
                            onParamsChange(next)
                            EngineBridge.preview(next)
                        }
                        SliderRow("Light Power", params.lightPower, 5f, 120f, "${params.lightPower.toInt()}") {
                            val next = params.copy(lightPower = it)
                            onParamsChange(next)
                            EngineBridge.nativeUpdateLight(next.lightPower, next.lightSize)
                            EngineBridge.preview(next)
                        }
                        SliderRow("Light Size", params.lightSize, 0.1f, 0.9f, String.format("%.2f", params.lightSize)) {
                            val next = params.copy(lightSize = it)
                            onParamsChange(next)
                            EngineBridge.nativeUpdateLight(next.lightPower, next.lightSize)
                            EngineBridge.preview(next)
                        }
                        SliderRow("Glass IOR", glassIor, 1.1f, 2.6f, String.format("%.2f", glassIor)) {
                            glassIor = it
                            EngineBridge.nativeUpdateMaterial(6, 0.98f, 0.99f, 1.0f, 0.0f, 0.0f, it)
                        }
                        SliderRow("Gold Roughness", goldRough, 0.05f, 1.0f, String.format("%.2f", goldRough)) {
                            goldRough = it
                            EngineBridge.nativeUpdateMaterial(5, 0.92f, 0.72f, 0.26f, it, 1.0f, 1.5f)
                        }
                        ToggleRow("Spectral Dispersion", params.spectralDispersion) {
                            onParamsChange(params.copy(spectralDispersion = it))
                        }
                    }
                    1 -> {
                        SliderRow("Max Bounces", params.maxBounces.toFloat(), 2f, 16f, "${params.maxBounces}") {
                            onParamsChange(params.copy(maxBounces = it.toInt()))
                        }
                        SliderRow("Prepass Seeds", params.prepassSeeds.toFloat(), 1f, 16f, "${params.prepassSeeds}") {
                            onParamsChange(params.copy(prepassSeeds = it.toInt()))
                        }
                        ToggleRow("Wave64 ReSTIR Reuse", params.restirSpatial) {
                            onParamsChange(params.copy(restirSpatial = it))
                        }
                        SliderRow("FBPS Global Steps", params.fbpsGlobalSteps.toFloat(), 1f, 16f, "${params.fbpsGlobalSteps}") {
                            onParamsChange(params.copy(fbpsGlobalSteps = it.toInt()))
                        }
                        SliderRow("Tau Max", params.tauMax, 0.05f, 1.0f, String.format("%.2f", params.tauMax)) {
                            onParamsChange(params.copy(tauMax = it))
                        }
                        SliderRow("Grad Beta", params.gradBeta, 0.0f, 4.0f, String.format("%.2f", params.gradBeta)) {
                            onParamsChange(params.copy(gradBeta = it))
                        }
                        SliderRow("Refresh Rate", params.refreshRate, 0.01f, 1.0f, String.format("%.2f", params.refreshRate)) {
                            onParamsChange(params.copy(refreshRate = it))
                        }
                    }
                    2 -> {
                        SliderRow("MEMLT Roughness", params.memltRough, 0.01f, 0.8f, String.format("%.2f", params.memltRough)) {
                            onParamsChange(params.copy(memltRough = it))
                        }
                        SliderRow("Manifold Iters", params.manifoldIters.toFloat(), 1f, 8f, "${params.manifoldIters}") {
                            onParamsChange(params.copy(manifoldIters = it.toInt()))
                        }
                        SliderRow("LM Damping", params.lmDamping, 0.001f, 0.5f, String.format("%.3f", params.lmDamping)) {
                            onParamsChange(params.copy(lmDamping = it))
                        }
                        ToggleRow("2D Octahedral Guiding", params.guiding2D) {
                            onParamsChange(params.copy(guiding2D = it))
                        }
                        SliderRow("FBPS Local Steps", params.fbpsLocalSteps.toFloat(), 1f, 16f, "${params.fbpsLocalSteps}") {
                            onParamsChange(params.copy(fbpsLocalSteps = it.toInt()))
                        }
                        SliderRow("ERPT Chains", params.erptChains.toFloat(), 1f, 8f, "${params.erptChains}") {
                            onParamsChange(params.copy(erptChains = it.toInt()))
                        }
                        SliderRow("RB Disc Thresh", params.rbDiscThresh, 0.05f, 2.0f, String.format("%.2f", params.rbDiscThresh)) {
                            onParamsChange(params.copy(rbDiscThresh = it))
                        }
                    }
                    3 -> {
                        SliderRow("GDPT Alpha", params.gdptAlpha, 0.1f, 5.0f, String.format("%.2f", params.gdptAlpha)) {
                            onParamsChange(params.copy(gdptAlpha = it))
                        }
                        SliderRow("GDPT Grad W", params.gdptGradW, 0.0f, 2.0f, String.format("%.2f", params.gdptGradW)) {
                            onParamsChange(params.copy(gdptGradW = it))
                        }
                        ToggleRow("Huber Grad Clamp", params.robustGradClamp) {
                            onParamsChange(params.copy(robustGradClamp = it))
                        }
                        SliderRow("PCG Max Iters", params.pcgMaxIters.toFloat(), 4f, 48f, "${params.pcgMaxIters}") {
                            onParamsChange(params.copy(pcgMaxIters = it.toInt()))
                        }
                        SliderRow("Exposure (EV)", params.exposure, -4f, 4f, String.format("%.2f", params.exposure)) {
                            onParamsChange(params.copy(exposure = it))
                        }
                        ToggleRow("A/B Split Compare", params.compareAB) {
                            onParamsChange(params.copy(compareAB = it))
                        }
                        if (params.compareAB) {
                            SliderRow("Split Position", params.splitPos, 0.05f, 0.95f, String.format("%.2f", params.splitPos)) {
                                onParamsChange(params.copy(splitPos = it))
                            }
                        }
                        val views = listOf("Final", "Primal", "|Grad|", "SpecMask")
                        Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                            views.forEachIndexed { i, v ->
                                ActionBtn(v, accent = params.debugView == i, modifier = Modifier.weight(1f)) {
                                    onParamsChange(params.copy(debugView = i))
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun ActionBtn(
    label: String,
    accent: Boolean = false,
    danger: Boolean = false,
    modifier: Modifier = Modifier,
    onClick: () -> Unit
) {
    val borderCol = when {
        danger -> OledColors.ErrorRed
        accent -> OledColors.AccentGreen
        else -> OledColors.Border
    }
    val txtCol = when {
        danger -> OledColors.ErrorRed
        accent -> OledColors.AccentGreen
        else -> OledColors.TextPrimary
    }
    Box(
        modifier = modifier
            .height(32.dp)
            .border(1.dp, borderCol)
            .background(OledColors.Surface)
            .clickable { onClick() },
        contentAlignment = Alignment.Center
    ) {
        Text(text = label, color = txtCol, fontSize = 10.sp, maxLines = 1)
    }
}

@Composable
private fun SliderRow(label: String, value: Float, min: Float, max: Float, readout: String, onChange: (Float) -> Unit) {
    Column {
        Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
            Text(label, color = OledColors.TextMuted, fontSize = 11.sp)
            Text(readout, color = OledColors.AccentGreen, fontSize = 11.sp)
        }
        Slider(
            value = value.coerceIn(min, max),
            onValueChange = onChange,
            valueRange = min..max,
            colors = SliderDefaults.colors(
                thumbColor = OledColors.AccentGreen,
                activeTrackColor = OledColors.AccentGreen,
                inactiveTrackColor = OledColors.Border
            ),
            modifier = Modifier.height(24.dp)
        )
    }
}

@Composable
private fun ToggleRow(label: String, checked: Boolean, onChange: (Boolean) -> Unit) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(label, color = OledColors.TextMuted, fontSize = 11.sp)
        Switch(
            checked = checked,
            onCheckedChange = onChange,
            colors = SwitchDefaults.colors(
                checkedThumbColor = OledColors.Black,
                checkedTrackColor = OledColors.AccentGreen,
                uncheckedTrackColor = OledColors.Surface
            )
        )
    }
}

@Composable
private fun ConsolePanel(
    logs: String,
    filter: String,
    onFilterChange: (String) -> Unit,
    onCopy: () -> Unit,
    onExport: () -> Unit,
    onClear: () -> Unit,
    modifier: Modifier = Modifier
) {
    Column(
        modifier = modifier
            .fillMaxWidth()
            .border(1.dp, OledColors.Border)
            .background(OledColors.Black)
            .padding(6.dp)
    ) {
        Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
            listOf("ALL", "ERR", "PERF", "PARAMS").forEach { f ->
                ActionBtn(f, accent = filter == f, modifier = Modifier.weight(1f)) { onFilterChange(f) }
            }
            ActionBtn("COPY", modifier = Modifier.weight(0.9f), onClick = onCopy)
            ActionBtn("SAVE", modifier = Modifier.weight(0.9f), onClick = onExport)
            ActionBtn("CLR", danger = true, modifier = Modifier.weight(0.8f), onClick = onClear)
        }
        Spacer(Modifier.height(4.dp))
        val lines = remember(logs, filter) {
            logs.lineSequence().filter {
                filter == "ALL" || it.contains("[$filter]")
            }.toList()
        }
        Column(
            modifier = Modifier
                .weight(1f)
                .fillMaxWidth()
                .verticalScroll(rememberScrollState())
        ) {
            lines.forEach { line ->
                val c = when {
                    line.contains("[ERR]") -> OledColors.ErrorRed
                    line.contains("[WARN]") -> OledColors.WarnAmber
                    line.contains("[PERF]") -> OledColors.PerfCyan
                    line.contains("[OK]") -> OledColors.AccentGreen
                    line.contains("[PARAMS]") -> OledColors.TextMuted
                    else -> OledColors.TextPrimary
                }
                Text(text = line, color = c, fontSize = 10.sp, lineHeight = 13.sp)
            }
        }
    }
}
