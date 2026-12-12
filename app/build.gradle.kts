import java.io.File

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose")
}

android {
    namespace = "com.cornell.vulkan"
    compileSdk = 35

        sourceSets {
        getByName("main") {
            shaders.setSrcDirs(emptyList<String>())
        }
    }

    defaultConfig {
        applicationId = "com.cornell.vulkan"
        minSdk = 26
        targetSdk = 35
        versionCode = 1
        versionName = "1.0.0"

        ndk {
            abiFilters += "arm64-v8a"
        }

        externalNativeBuild {
            cmake {
                cppFlags += listOf("-std=c++20", "-O3", "-fexceptions", "-frtti")
                arguments += listOf("-DANDROID_STL=c++_shared")
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro"
            )
        }
        debug {
            isMinifyEnabled = false
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions {
        jvmTarget = "17"
    }
    buildFeatures {
        compose = true
    }
    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }
    packaging {
        resources {
            excludes += "/META-INF/{AL2.0,LGPL2.1}"
        }
    }
}

val compileVulkanShaders by tasks.registering {
    val shaderDir = file("src/main/shaders")
    val outDir = file("src/main/assets/shaders")
    inputs.dir(shaderDir)
    outputs.dir(outDir)

    doLast {
        outDir.mkdirs()
        val prebuilt = outDir.listFiles { f -> f.extension == "spv" }
        val ndkDir = android.ndkDirectory
        val osTag = when {
            System.getProperty("os.name").lowercase().contains("win") -> "windows-x86_64"
            System.getProperty("os.name").lowercase().contains("mac") -> "darwin-x86_64"
            else -> "linux-x86_64"
        }
        val exeSuffix = if (osTag.startsWith("win")) ".exe" else ""
        val glslang = File(ndkDir, "shader-tools/$osTag/glslangValidator$exeSuffix")
        if (glslang.exists()) {
            shaderDir.listFiles { f -> f.extension == "comp" }?.forEach { src ->
                val outSpv = File(outDir, "${src.nameWithoutExtension}.spv")
                providers.exec {
                    commandLine(
                        glslang.absolutePath,
                        "-V", "--target-env", "vulkan1.1",
                        "-I${shaderDir.absolutePath}",
                        src.absolutePath,
                        "-o", outSpv.absolutePath
                    )
                }.result.get()
            }
        } else if (prebuilt == null || prebuilt.isEmpty()) {
            throw GradleException("glslangValidator not found at ${glslang.absolutePath} and no prebuilt .spv files present.")
        }
    }
}

tasks.named("preBuild") {
    dependsOn(compileVulkanShaders)
}

dependencies {
    val composeBom = platform("androidx.compose:compose-bom:2024.10.01")
    implementation(composeBom)
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.activity:activity-compose:1.9.3")
    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.material3:material3")
    implementation("androidx.compose.foundation:foundation")
    implementation("androidx.lifecycle:lifecycle-runtime-ktx:2.8.7")
}
