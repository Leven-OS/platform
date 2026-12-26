// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Replacements for Windows programs and how to detect their installers
QtObject {
    // Windows program and its replacement; add only verified facts, see docs/specification/14
    function identical(p) { return p.instead === qsTr("The same program") }
    // file = installer name without extension, verified only; bundle = .deb/.rpm name
    readonly property var following: [
        { label: "Thunderbird", instead: qsTr("The same program"), names: ["org.mozilla.thunderbird", "thunderbird"], file: "thunderbird setup [\\d.]+" },
        { label: "LibreOffice", instead: qsTr("The same program"), names: ["org.libreoffice.LibreOffice", "libreoffice-startcenter"], file: "libreoffice_[\\d.]+_win_(x86-64|aarch64)" },
        { label: "GIMP", instead: qsTr("The same program"), names: ["org.gimp.GIMP", "gimp"], file: "gimp-[\\d.]+-setup(-\\d)?" },
        { label: "Krita", instead: qsTr("The same program"), names: ["org.kde.krita"], file: "krita-((x64-)?[\\d.]+-setup|[\\d.]+-x86_64)" },
        { label: "darktable", instead: qsTr("The same program"), names: ["org.darktable.Darktable", "darktable"], file: "darktable-[\\d.]+-(win64|woa64)" },
        { label: "KeePassXC", instead: qsTr("The same program"), names: ["org.keepassxc.KeePassXC"], file: "keepassxc-[\\d.]+-(x64|arm64)" },
        { label: "qBittorrent", instead: qsTr("The same program"), names: ["org.qbittorrent.qBittorrent"], file: "qbittorrent_[\\d.]+(_lt\\d+)?_x64_setup" },
        { label: "Heroic", bundle: "heroic", instead: qsTr("The same program"), names: ["com.heroicgameslauncher.hgl"], file: "heroic-[\\d.]+-(setup|portable|linux)-(x64|x86_64|arm64)" },
        { label: "FreeCAD", instead: qsTr("The same program"), names: ["org.freecad.FreeCAD"], file: "freecad_[\\d.]+-(windows|linux)-(x86_64|aarch64)(-installer)?" },
        { label: "Visual Studio Code", bundle: "code", instead: qsTr("The same program"), names: ["com.visualstudio.code", "code"], file: "vscode(user)?setup-(x64|arm64)-[\\d.]+" },
        { label: "Obsidian", bundle: "obsidian", instead: qsTr("The same program"), names: ["md.obsidian.Obsidian"] },
        { label: "Brave", bundle: "brave-browser", instead: qsTr("The same program"), names: ["com.brave.Browser"] },
        { label: "ONLYOFFICE", bundle: "onlyoffice-desktopeditors", instead: qsTr("The same program"), names: ["org.onlyoffice.desktopeditors"] },
        { label: "LocalSend", bundle: "localsend", instead: qsTr("The same program"), names: ["org.localsend.localsend_app"] },
        { label: "Proton Pass", bundle: "proton-pass", instead: qsTr("The same program"), names: ["me.proton.Pass"] }
    ]
    readonly property var groups: [
        { label: qsTr("Internet and mail"), programs: [
            { label: "Google Chrome", bundle: "google-chrome-stable", file: "chromesetup|googlechromestandaloneenterprise64", instead: qsTr("The same program"), names: ["com.google.Chrome", "google-chrome"] },
            { label: "Microsoft Edge", bundle: "microsoft-edge-stable", instead: qsTr("The same program"), names: ["com.microsoft.Edge", "microsoft-edge"] },
            { label: "Firefox", file: "firefox (installer|setup [\\d.]+)", instead: qsTr("The same program"), names: ["org.mozilla.firefox", "firefox"], words: "mozilla" },
            { label: "Opera", file: "operasetup", instead: qsTr("The same program"), names: ["com.opera.Opera", "opera"] },
            { label: "Outlook", instead: "Thunderbird", description: qsTr("Sign in with your address and the mail on the server comes by itself. Outlook works on the web too."), names: ["org.mozilla.thunderbird", "thunderbird"], web: "https://outlook.com", words: "mail posta windows" }
        ] },
        { label: qsTr("Office and documents"), programs: [
            { label: "Word, Excel, PowerPoint", instead: "LibreOffice", description: qsTr("Opens and saves the same files, complicated ones can look a little different. Microsoft offers its own version free on the web."), names: ["org.libreoffice.LibreOffice", "libreoffice-startcenter"], web: "https://www.office.com", words: "office microsoft 365 docx xlsx tabulky prezentace" },
            { label: "eObčanka", bundle: "eObcanka", file: "eobcanka_x(64|86)", instead: qsTr("Nothing yet"), description: qsTr("Signing in with an ID card in a reader doesn't work here yet. You can sign in to government offices in the browser with your bank identity."), web: "https://portal.gov.cz", unavailable: true, words: "obcanka urad portal obcana identita" },
            { label: "Adobe Reader", instead: qsTr("PDF viewer"), names: ["@.pdf"], words: "acrobat pdf" },
            { label: "Notepad, Notepad++", file: { "Notepad++": "npp\\.[\\d.]+\\.installer(\\.(x64|arm64))?" }, instead: qsTr("Text Editor"), names: ["@.editor"], words: "poznamkovy blok" }
        ] },
        { label: qsTr("Calls and messages"), programs: [
            { label: "WhatsApp", instead: qsTr("On the web"), description: qsTr("Open the page and scan the code with your phone."), web: "https://web.whatsapp.com" },
            { label: "Microsoft Teams", file: "msteamssetup", instead: qsTr("On the web"), description: qsTr("The program isn't made for Linux, the web version works in the browser."), web: "https://teams.microsoft.com" },
            { label: "Zoom", bundle: "zoom", file: "zoominstaller(full)?", instead: qsTr("The same program"), names: ["us.zoom.Zoom", "Zoom"] },
            { label: "Viber", bundle: "viber", file: "vibersetup", instead: qsTr("The same program"), names: ["com.viber.Viber", "viber"] },
            { label: "Telegram", file: "td-setup-win-(x64|arm64)-[\\d.]+", instead: qsTr("The same program"), names: ["org.telegram.desktop"] },
            { label: "Signal", file: "signal-desktop-win-((x64|arm64)-)?[\\d.]+", instead: qsTr("The same program"), names: ["org.signal.Signal", "signal-desktop"] },
            { label: "Discord", bundle: "discord", file: "discordsetup", instead: qsTr("The same program"), names: ["com.discordapp.Discord", "discord"] },
            { label: "Skype", instead: qsTr("Nowhere any more"), description: qsTr("Microsoft closed Skype in May 2025."), unavailable: true }
        ] },
        { label: qsTr("Photos, video and music"), programs: [
            { label: "Photoshop", instead: "GIMP", description: qsTr("Photoshop is only for Windows and Mac. GIMP edits photos too, but it is operated differently."), names: ["org.gimp.GIMP", "gimp"], words: "adobe" },
            { label: "Lightroom", instead: "darktable", names: ["org.darktable.Darktable", "darktable"], words: "adobe raw" },
            { label: "Illustrator", instead: "Inkscape", names: ["org.inkscape.Inkscape", "inkscape"], words: "adobe corel" },
            { label: "Premiere Pro", instead: "Kdenlive", description: qsTr("DaVinci Resolve is made for Linux too, on its maker's page."), names: ["org.kde.kdenlive", "kdenlive"], web: "https://www.blackmagicdesign.com/products/davinciresolve", words: "adobe strih video movie maker" },
            { label: qsTr("Paint"), instead: "KolourPaint", names: ["org.kde.kolourpaint"], words: "paint kresleni" },
            { label: qsTr("Photos"), instead: qsTr("Photos"), names: ["@.photos"], words: "obrazky prohlizec" },
            { label: qsTr("Media Player"), instead: qsTr("Player"), names: ["@.player"], words: "windows video hudba filmy" },
            { label: "VLC", file: "vlc-[\\d.]+-win(32|64)", instead: qsTr("The same program"), names: ["org.videolan.VLC", "vlc"] },
            { label: "Spotify", file: "spotifysetup", instead: qsTr("The same program"), names: ["com.spotify.Client", "spotify"] },
            { label: "Apple Music, iTunes", file: { "iTunes": "itunes64setup" }, instead: qsTr("On the web"), description: qsTr("Apple Music plays in the browser."), web: "https://music.apple.com" },
            { label: "Audacity", file: "audacity-win-[\\d.]+-(x86_64|arm64)", instead: qsTr("The same program"), names: ["org.audacityteam.Audacity", "audacity"] },
            { label: "OBS Studio", file: "obs-studio-[\\d.]+-windows-(x64|arm64)-installer", instead: qsTr("The same program"), names: ["com.obsproject.Studio"] },
            { label: "Blender", instead: qsTr("The same program"), names: ["org.blender.Blender", "blender"] }
        ] },
        { label: qsTr("Files and tools"), programs: [
            { label: "WinRAR, 7-Zip", file: { "WinRAR": "winrar-x64-\\d+[a-z]*", "7-Zip": "7z\\d+(-(x64|arm|arm64))?" }, instead: qsTr("Files"), description: qsTr("Files unpack archives by themselves, right-click one."), names: ["@.files"], words: "zip rar" },
            { label: "OneDrive", file: "onedrivesetup", instead: qsTr("On the web"), description: qsTr("Files are on the page, they don't copy to this computer by themselves."), web: "https://onedrive.live.com" },
            { label: qsTr("Google Drive"), file: "googledrivesetup", instead: qsTr("On the web"), description: qsTr("Files are on the page, they don't copy to this computer by themselves."), web: "https://drive.google.com" },
            { label: "Dropbox", bundle: "dropbox", file: "dropboxinstaller", instead: qsTr("The same program"), names: ["com.dropbox.Client", "dropbox"] },
            { label: "uTorrent", file: "utorrent_installer", instead: "qBittorrent", names: ["org.qbittorrent.qBittorrent"], words: "bittorrent" },
            { label: "KeePass", file: "keepass-[\\d.]+(-setup)?", instead: "KeePassXC", description: qsTr("Opens the same password file."), names: ["org.keepassxc.KeePassXC"], words: "passwords" },
            { label: "TeamViewer", bundle: "teamviewer", file: "teamviewer_setup(_x64)?", instead: qsTr("The same program"), names: ["com.teamviewer.TeamViewer"], web: "https://www.teamviewer.com/en/download/linux/", words: "vzdalena pomoc" },
            { label: "AnyDesk", bundle: "anydesk", file: "anydesk", instead: qsTr("The same program"), names: ["com.anydesk.Anydesk", "anydesk"], words: "vzdalena pomoc" },
            { label: "AutoCAD", instead: "FreeCAD", description: qsTr("AutoCAD is only for Windows and Mac. FreeCAD works differently, try it on your drawings before you switch."), names: ["org.freecad.FreeCAD"], words: "autodesk vykresy dwg" }
        ] },
        { label: qsTr("Games"), programs: [
            { label: "Steam", bundle: "steam-launcher", file: "steamsetup", instead: qsTr("The same program"), description: qsTr("Many games for Windows run in it too, but not all of them."), names: ["com.valvesoftware.Steam", "steam"] },
            { label: "Epic Games", file: "epicinstaller-[\\d.]+", instead: "Heroic", names: ["com.heroicgameslauncher.hgl"] },
            { label: "Minecraft Java", bundle: "minecraft-launcher", file: "minecraftinstaller", instead: qsTr("The same program"), names: ["com.mojang.Minecraft", "minecraft-launcher"] },
            { label: "Fortnite", instead: qsTr("On trial"), description: qsTr("Its maker is testing it on Linux since December 2026. It needs a newer computer with Secure Boot and TPM 2.0."), words: "epic" },
            { label: "League of Legends", instead: qsTr("Nothing yet"), description: qsTr("Its protection against cheating doesn't work on Linux."), unavailable: true, words: "riot lol" },
            { label: "Roblox", file: "(version-[0-9a-f]+-)?robloxplayerinstaller", instead: qsTr("Nothing yet"), description: qsTr("Its maker doesn't support Linux."), unavailable: true }
        ] }
    ]
}
