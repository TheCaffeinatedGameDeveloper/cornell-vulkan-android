package com.cornell.vulkan.ui

import org.json.JSONObject

data class RenderParams(
    val res: Int = 256,
    val maxBounces: Int = 12,
    val rrStart: Int = 4,
    val rrMax: Float = 0.95f,
    val camX: Float = 0.0f,
    val camY: Float = 0.0f,
    val camZ: Float = 2.85f,
    val fovDeg: Float = 45.0f,
    val rotX: Float = 0.0f,
    val rotY: Float = 0.0f,
    val rotZ: Float = 0.0f,
    val exposure: Float = 0.0f,
    val lightPower: Float = 40.0f,
    val lightSize: Float = 0.55f,
    val autoLockLight: Boolean = false,
    val sbvhAlpha: Float = 0.00001f,
    val seed: Int = 1337,
    val prepassSeeds: Int = 4,
    val restirSpatial: Boolean = true,
    val fbpsGlobalSteps: Int = 6,
    val tauMax: Float = 0.25f,
    val gradBeta: Float = 1.5f,
    val refreshRate: Float = 0.15f,
    val memltRough: Float = 0.30f,
    val manifoldIters: Int = 4,
    val lmDamping: Float = 0.05f,
    val guiding2D: Boolean = true,
    val fbpsLocalSteps: Int = 4,
    val erptChains: Int = 4,
    val erptQuantumScale: Float = 1.0f,
    val rbDiscThresh: Float = 0.25f,
    val gdptAlpha: Float = 2.0f,
    val gdptGradW: Float = 1.0f,
    val robustGradClamp: Boolean = true,
    val pcgMaxIters: Int = 16,
    val pcgTol: Float = 1e-4f,
    val spectralDispersion: Boolean = false,
    val abbeNumber: Float = 42.0f,
    val debugView: Int = 0,
    val compareAB: Boolean = false,
    val splitPos: Float = 0.5f
) {
    fun toFloatArray(): FloatArray = floatArrayOf(
        res.toFloat(),
        maxBounces.toFloat(),
        rrStart.toFloat(),
        rrMax,
        camX, camY, camZ, fovDeg,
        rotX, rotY, rotZ, exposure,
        lightPower, lightSize, if (autoLockLight) 1f else 0f, sbvhAlpha,
        seed.toFloat(),
        prepassSeeds.toFloat(),
        if (restirSpatial) 1f else 0f,
        fbpsGlobalSteps.toFloat(),
        tauMax,
        gradBeta,
        refreshRate,
        memltRough,
        manifoldIters.toFloat(),
        lmDamping,
        if (guiding2D) 1f else 0f,
        fbpsLocalSteps.toFloat(),
        erptChains.toFloat(),
        erptQuantumScale,
        rbDiscThresh,
        gdptAlpha,
        gdptGradW,
        if (robustGradClamp) 1f else 0f,
        pcgMaxIters.toFloat(),
        pcgTol,
        if (spectralDispersion) 1f else 0f,
        abbeNumber,
        debugView.toFloat(),
        if (compareAB) 1f else 0f,
        splitPos
    )

    fun toJson(): String = JSONObject().apply {
        put("res", res)
        put("maxBounces", maxBounces)
        put("prepassSeeds", prepassSeeds)
        put("fbpsGlobalSteps", fbpsGlobalSteps)
        put("memltRough", memltRough)
        put("erptChains", erptChains)
        put("gdptAlpha", gdptAlpha)
        put("pcgMaxIters", pcgMaxIters)
        put("exposure", exposure)
    }.toString()

    companion object {
        fun fromJson(raw: String?): RenderParams {
            if (raw.isNullOrBlank()) return RenderParams()
            return runCatching {
                val o = JSONObject(raw)
                val d = RenderParams()
                d.copy(
                    res = o.optInt("res", d.res),
                    maxBounces = o.optInt("maxBounces", d.maxBounces),
                    prepassSeeds = o.optInt("prepassSeeds", d.prepassSeeds),
                    fbpsGlobalSteps = o.optInt("fbpsGlobalSteps", d.fbpsGlobalSteps),
                    memltRough = o.optDouble("memltRough", d.memltRough.toDouble()).toFloat(),
                    erptChains = o.optInt("erptChains", d.erptChains),
                    gdptAlpha = o.optDouble("gdptAlpha", d.gdptAlpha.toDouble()).toFloat(),
                    pcgMaxIters = o.optInt("pcgMaxIters", d.pcgMaxIters),
                    exposure = o.optDouble("exposure", d.exposure.toDouble()).toFloat()
                )
            }.getOrDefault(RenderParams())
        }

        fun fast128() = RenderParams(res = 128, prepassSeeds = 2, fbpsGlobalSteps = 4, fbpsLocalSteps = 2, erptChains = 2, pcgMaxIters = 12)
        fun balanced256() = RenderParams(res = 256, prepassSeeds = 4, fbpsGlobalSteps = 6, fbpsLocalSteps = 4, erptChains = 4, pcgMaxIters = 16)
        fun caustic512() = RenderParams(res = 512, prepassSeeds = 8, fbpsGlobalSteps = 10, manifoldIters = 6, fbpsLocalSteps = 6, erptChains = 6, pcgMaxIters = 24, spectralDispersion = true)
    }
}
