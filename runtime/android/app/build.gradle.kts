import java.util.Properties

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

kotlin {
    compilerOptions {
        jvmTarget.set(org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17)
    }
}

// Load generated/android.properties (emitted from package.blood + info.json) if present.
val generatedProps = Properties().apply {
    val f = rootProject.file("../../generated/android.properties")
    if (f.exists()) {
        f.inputStream().use { load(it) }
    }
}

fun bloodProp(key: String, default: String): String =
    (project.findProperty(key) as String?) ?: generatedProps.getProperty(key) ?: default

val bloodAppName = bloodProp("blood2d.appName", "Blood2D App")
val bloodAppId = bloodProp("blood2d.appId", "dev.blood2d.app")
val bloodPkgName = bloodProp("blood2d.pkgName", bloodAppId.substringAfterLast('.'))
    .lowercase()
    .replace(Regex("[^a-z0-9_-]"), "")
    .ifEmpty { "app" }
val bloodVersionName = bloodProp("blood2d.versionName", "0.1.0")
val bloodVersionCode = bloodProp("blood2d.versionCode", "1").toInt()
val bloodOrientation = bloodProp("blood2d.orientation", "portrait")
val bloodMinSdk = bloodProp("blood2d.minSdk", "28").toInt()
val bloodRenderer = bloodProp("blood2d.renderer", "vulkan").lowercase()
val bloodPresentMode = bloodProp("blood2d.presentMode", "mailbox").lowercase()
val bloodDebugHud = bloodProp("blood2d.debugHud", "true").toBooleanStrictOrNull() ?: true
val bloodOutputDir = file(bloodProp("blood2d.outputDir", rootProject.file("../../build/outputs").absolutePath))
val bloodIconResDir = rootProject.file("../../build/android-res")
val hasCustomIcon = File(bloodIconResDir, "mipmap-nodpi/blood2d_custom_icon.png").exists()

require(bloodRenderer in setOf("vulkan", "gles3", "auto")) {
    "Invalid blood2d.renderer='$bloodRenderer' (expected vulkan, gles3, or auto)"
}
require(bloodPresentMode in setOf("mailbox", "fifo")) {
    "Invalid blood2d.presentMode='$bloodPresentMode' (expected mailbox or fifo)"
}

val releaseKeystorePath = System.getenv("BLOOD2D_KEYSTORE")
val hasReleaseSigning = !releaseKeystorePath.isNullOrBlank() && file(releaseKeystorePath).exists()

val enableVulkan = bloodRenderer == "vulkan" || bloodRenderer == "auto"
val enableGles3 = bloodRenderer == "gles3" || bloodRenderer == "auto"

android {
    namespace = "dev.blood2d.poc"
    compileSdk = 36
    ndkVersion = "28.2.13676358"

    buildFeatures {
        buildConfig = true
    }

    defaultConfig {
        applicationId = bloodAppId
        minSdk = bloodMinSdk
        targetSdk = 36
        versionCode = bloodVersionCode
        versionName = bloodVersionName

        resValue("string", "app_name", bloodAppName)
        manifestPlaceholders["screenOrientation"] = bloodOrientation
        manifestPlaceholders["appIcon"] = if (hasCustomIcon) "@mipmap/blood2d_custom_icon" else "@mipmap/ic_launcher"

        buildConfigField("String", "RENDERER_MODE", "\"$bloodRenderer\"")
        buildConfigField("boolean", "ENABLE_VULKAN", enableVulkan.toString())
        buildConfigField("boolean", "ENABLE_GLES3", enableGles3.toString())
        buildConfigField("boolean", "ENABLE_DEBUG_HUD", bloodDebugHud.toString())

        ndk {
            abiFilters += listOf("arm64-v8a")
        }

        externalNativeBuild {
            cmake {
                arguments += listOf(
                    "-DANDROID_STL=none",
                    "-DBLOOD2D_ENABLE_VULKAN=${if (enableVulkan) "ON" else "OFF"}",
                    "-DBLOOD2D_VK_PRESENT_FIFO=${if (bloodPresentMode == "fifo") "ON" else "OFF"}",
                )
            }
        }
    }

    signingConfigs {
        if (hasReleaseSigning) {
            create("release") {
                storeFile = file(releaseKeystorePath!!)
                storePassword = System.getenv("BLOOD2D_KEYSTORE_PASSWORD") ?: ""
                keyAlias = System.getenv("BLOOD2D_KEY_ALIAS") ?: ""
                keyPassword = System.getenv("BLOOD2D_KEY_PASSWORD") ?: ""
            }
        }
    }

    buildTypes {
        getByName("release") {
            if (hasReleaseSigning) {
                signingConfig = signingConfigs.getByName("release")
            }
        }
    }

    sourceSets {
        getByName("main") {
            if (hasCustomIcon) {
                res.srcDir(bloodIconResDir)
            }
            if (enableVulkan) {
                java.srcDir("src/rendererVulkan/kotlin")
            }
            if (enableGles3) {
                java.srcDir("src/rendererGles3/kotlin")
            }
            when (bloodRenderer) {
                "vulkan" -> java.srcDir("src/modeVulkan/kotlin")
                "gles3" -> java.srcDir("src/modeGles3/kotlin")
                else -> java.srcDir("src/modeAuto/kotlin")
            }
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    packaging {
        jniLibs {
            useLegacyPackaging = false
        }
    }
}

dependencies {
    // Intentionally empty: zero external runtime dependencies.
}

// Mirror final APK / AAB deliverables into project-level build/outputs/{apk,aab}/
// (keeping Gradle's intermediate files out of the top-level output folder).
fun registerOutputExport(
    taskName: String,
    sourceSubdir: String,
    extension: String,
    destSubdir: String,
    variantLabel: String,
) {
    val srcDir = layout.buildDirectory.dir(sourceSubdir)
    val outDir = bloodOutputDir.resolve(destSubdir)
    val baseName = "$bloodPkgName-$bloodRenderer-$variantLabel"
    tasks.matching { it.name == taskName }.configureEach {
        doLast {
            val files = srcDir.get().asFile.listFiles { f ->
                f.isFile && f.name.endsWith(".$extension")
            }?.sortedBy { it.name }.orEmpty()
            if (files.isEmpty()) return@doLast
            outDir.mkdirs()
            for (src in files) {
                val suffix = if (src.name.contains("-unsigned.")) "-unsigned" else ""
                val dst = outDir.resolve("$baseName$suffix.$extension")
                src.copyTo(dst, overwrite = true)
                println("Blood2D output -> ${dst.absolutePath} (${dst.length()} bytes)")
            }
        }
    }
}

afterEvaluate {
    registerOutputExport("assembleDebug", "outputs/apk/debug", "apk", "apk", "debug")
    registerOutputExport("assembleRelease", "outputs/apk/release", "apk", "apk", "release")
    registerOutputExport("bundleDebug", "outputs/bundle/debug", "aab", "aab", "debug")
    registerOutputExport("bundleRelease", "outputs/bundle/release", "aab", "aab", "release")
}
