package com.cornell.vulkan

import android.content.res.AssetManager
import android.view.Surface
import com.cornell.vulkan.ui.RenderParams
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import org.json.JSONObject
import java.nio.ByteBuffer

data class RenderStatus(
    val isRendering: Boolean = false,
    val stage: Int = 0,
    val progress: Float = 0f,
    val gpuMs: Float = 0f,
    val hash: String = "0",
    val text: String = "Ready"
)

object EngineBridge {
    init {
        System.loadLibrary("cornell_vulkan")
    }

    private val _status = MutableStateFlow(RenderStatus())
    val status: StateFlow<RenderStatus> = _status

    private val _logs = MutableStateFlow("")
    val logs: StateFlow<String> = _logs

    private var exportDirectBuf: ByteBuffer = ByteBuffer.allocateDirect(2048 * 2048 * 4)

    fun refreshTelemetry() {
        _logs.value = nativeGetLogs()
        val raw = nativeGetStatusJson()
        runCatching {
            val obj = JSONObject(raw)
            _status.value = RenderStatus(
                isRendering = obj.optBoolean("rendering", false),
                stage = obj.optInt("stage", 0),
                progress = obj.optDouble("progress", 0.0).toFloat(),
                gpuMs = obj.optDouble("gpuMs", 0.0).toFloat(),
                hash = obj.optString("hash", "0"),
                text = obj.optString("text", "Ready")
            )
        }
    }

    fun startRender(params: RenderParams, refine: Boolean) {
        nativeStartRender(params.toFloatArray(), refine)
        refreshTelemetry()
    }

    fun preview(params: RenderParams) {
        nativePreview(params.toFloatArray())
    }

    fun exportPNG(): ByteArray? = nativeExportPNG(exportDirectBuf)

    external fun nativeInit(assetManager: AssetManager, filesDir: String): Boolean
    external fun nativeShutdown()
    external fun nativeOnSurfaceCreated(surface: Surface)
    external fun nativeOnSurfaceChanged(width: Int, height: Int)
    external fun nativeOnSurfaceDestroyed()
    external fun nativeStartRender(params: FloatArray, refine: Boolean)
    external fun nativePreview(params: FloatArray)
    external fun nativeCancel()
    external fun nativeUpdateLight(power: Float, size: Float)
    external fun nativeSetThermalThrottled(throttled: Boolean)
    external fun nativeGetLogs(): String
    external fun nativeClearLogs()
    external fun nativeGetStatusJson(): String
    external fun nativeExportPNG(directBuf: ByteBuffer): ByteArray?
    external fun nativeImportMesh(ext: String, data: ByteArray): Boolean
    external fun nativeExportOBJ(): String
    external fun nativeInspectPixel(x: Int, y: Int, w: Int, h: Int)
    external fun nativeUpdateMaterial(matId: Int, r: Float, g: Float, b: Float, rough: Float, metal: Float, ior: Float)
}
