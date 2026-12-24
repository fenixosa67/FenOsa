plugins {
    id("com.android.application")
}

val release = providers.gradleProperty("fenoVersion").getOrElse(file("../../cmake/version.txt").readText().trim())
val (major, minor, patch) = release.split(".").map(String::toInt)
val keyFile = providers.environmentVariable("FENO_KEY_FILE").orNull

android {
    namespace = "io.github.fenixosa67.feno"
    compileSdk = 36

    defaultConfig {
        applicationId = "io.github.fenixosa67.feno"
        minSdk = 21 // Android 5.0
        targetSdk = 36
        versionName = release
        versionCode = major * 10000 + minor * 100 + patch
        // Where to look for a new version. Only tests/android/checks.py builds with another address, to try an update that is not out yet.
        val releases = providers.gradleProperty("fenoReleases").getOrElse("https://api.github.com/repos/fenixosa67/FenOsa/releases/latest")
        buildConfigField("String", "RELEASES", "\"$releases\"")
    }

    // The flags and the names of the countries are those of the desktop version.
    sourceSets["main"].assets.directories.addAll(listOf("../../res/fenosa", "../../res/font"))
    androidResources.ignoreAssetsPattern = "!*.sh:!*.ps1:!*.png:!TwemojiCOLR.ttf"

    signingConfigs {
        if (keyFile != null) create("release") {
            storeFile = file(keyFile)
            storePassword = System.getenv("FENO_KEY_PASSWORD")
            keyAlias = "feno"
            keyPassword = System.getenv("FENO_KEY_PASSWORD")
        }
    }
    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "keep.pro")
            // Without the key of the project the package can be tried, but not published: see .github/workflows/release.yml.
            signingConfig = signingConfigs.findByName("release") ?: signingConfigs.getByName("debug")
        }
    }

    // One package for each kind of processor, and one with all of them.
    splits {
        abi {
            isEnable = true
            reset()
            include("arm64-v8a", "armeabi-v7a", "x86_64", "x86")
            isUniversalApk = true
        }
    }
    // Packed libraries make the download less than half as large.
    packaging.jniLibs.useLegacyPackaging = true

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    buildFeatures.buildConfig = true
    lint {
        abortOnError = true
        checkReleaseBuilds = false
        disable += setOf("SetTextI18n", "HardcodedText", "QueryAllPackagesPermission", "OldTargetApi", "GradleDependency", "AndroidGradlePluginVersion")
    }
}

dependencies {
    implementation(files("libs/core.aar")) // made by script/build_android.sh from core/mobile
}
