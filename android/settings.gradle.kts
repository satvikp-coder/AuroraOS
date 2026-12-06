pluginManagement {
    repositories {
        google()
        mavenCentral()
        gradlePluginPortal()
    }
}

dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories {
        google()
        mavenCentral()
    }
}

rootProject.name = "AuroraOS-Android"

include(":app")
include(":core:model")
include(":core:broker")
include(":core:ai")
include(":core:voice")
include(":ui:glass")
