# SPDX-License-Identifier: GPL-3.0-only
#
# Drive builds (scaraemi/drivesync---vibescore): the app's own name, on Windows, macOS and Android.
#
# The app is built from VibeScore, which is built from MuseScore Studio; it is not affiliated with
# or endorsed by Muse Group / MuseScore Limited. The copyright notices stay in Help > About.
#
# Only what people see changes here. Settings, data folders, executables and the Android package id
# keep their old names, so an update keeps the settings, the Drive sign-in and the scores.
# To rename the app, change DRIVE_BRAND_NAME.

set(DRIVE_BRAND_NAME "Deriva")
set(DRIVE_BRAND_SOURCE_URL "https://github.com/scaraemi/drivesync---vibescore")

set(VS_BRAND_NAME "${DRIVE_BRAND_NAME}")
set(VS_BRAND_SOURCE_URL "${DRIVE_BRAND_SOURCE_URL}")
set(VS_BRAND_SUPPORT_URL "${DRIVE_BRAND_SOURCE_URL}/issues")  # Help > Ask for help, "Get help" buttons

if (NOT MUE_CONFIGURATION_IS_APPMOBILE)
    # Desktop: MobileBranding.cmake is not used; the version is the one of the code it is built from
    set(VS_BRAND_VERSION "${MUSE_APP_VERSION}")
endif()

# The identity the framework reports (window titles, About, installer, Start menu, macOS bundle name)
set(MUSE_APP_NAME_HUMAN_READABLE "${DRIVE_BRAND_NAME}")
set(MUSE_APP_NAME_HUMAN_READABLE_COMPAT "${DRIVE_BRAND_NAME}")
set(MUSE_APP_TITLE "${DRIVE_BRAND_NAME}")
set(MUSE_APP_TITLE_VERSION "${DRIVE_BRAND_NAME}")

if (NOT MUE_CONFIGURATION_IS_APPMOBILE)
    # Services of Muse Group, and what advertises them: MuseScore.com and Audio.com (cloud, publishing,
    # accounts), MuseHub and Muse Sounds, the update check against MuseScore releases (the Drive tab has
    # its own) and the MuseScore splash screen. The mobile configuration already leaves these out.
    set(MUSE_MODULE_CLOUD OFF)
    set(MUSE_MODULE_UPDATE OFF)
    set(MUSE_MODULE_MUSESAMPLER OFF) # Muse Sounds player, installed and updated through MuseHub
    set(MUE_BUILD_MUSESOUNDS_MODULE OFF)
    set(MUE_ENABLE_SPLASHSCREEN OFF)
endif()

# The Learn page: videos of the YouTube channel of MuseScore (desktop and mobile)
set(MUSE_MODULE_LEARN OFF)
