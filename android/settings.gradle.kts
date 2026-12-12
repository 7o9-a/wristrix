pluginManagement { repositories { google(); mavenCentral(); gradlePluginPortal() } }
dependencyResolutionManagement { repositories { google(); mavenCentral() } }
rootProject.name = "wristrix"
include(":app")
if (System.getenv("FAKE_PEBBLE") != null) include(":fakepebble")
