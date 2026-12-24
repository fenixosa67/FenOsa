// A tiny app for the checks: it opens an address when it is told to. There are two of them, so that one can be on a list.
// The third one tells what is on the screen: "uiautomator dump" waits for a quiet moment that a running clock never gives.
plugins {
    id("com.android.application")
}

android {
    namespace = "io.github.fenixosa67.probe"
    compileSdk = 36
    defaultConfig {
        minSdk = 21
        targetSdk = 30
        versionName = "1"
        versionCode = 1
    }
    flavorDimensions += "who"
    productFlavors {
        create("one") {
            dimension = "who"
            applicationId = "io.github.fenixosa67.probe.one"
        }
        create("two") {
            dimension = "who"
            applicationId = "io.github.fenixosa67.probe.two"
        }
        create("eye") {
            dimension = "who"
            applicationId = "io.github.fenixosa67.probe.eye"
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}
