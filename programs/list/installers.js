// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
.pragma library

// Programs also used from Windows that replace nothing, only recognized by file
function recognize(file, programs, bundle) {
    const name = String(file).split("/").pop()
    const dot = name.lastIndexOf(".")
    const suffix = dot > 0 ? name.slice(dot + 1).toLowerCase() : ""
    // What a downloaded file is, decided by name only: windows, appimage, bundle, ...
    const base = (dot > 0 ? name.slice(0, dot) : name).replace(/\s*\(\d+\)$/, "").trim()
    const v = { name: name, kind: suffix === "appimage" ? "appimage" : ["exe", "msi", ""].includes(suffix) ? "windows" : "component", program: null, label: "", searchField: "" }
    if (/\.(pdf|docx?|xlsx?|pptx?|od[tsp]|rtf|txt|jpe?g|png|gif|mp[34]|avi|mkv|zip|rar|7z|html?)$/i.test(base)) { v.kind = "skin"; return v }
    if (bundle && bundle.kind && bundle.kind !== "windows") {
        v.kind = "bundle"
        const j = bundle.name || ""
        if (bundle.kind === "deb" || bundle.kind === "rpm") for (const p of programs) if (j && [].concat(p.bundle || []).includes(j)) { v.program = p; v.label = p.label; return v }
        // Repeated download: "ChromeSetup (1).exe"
        if (/^(brscan|brother-|epson|cnijfilter|cnrdrvcups|canon-|hplip)|(pdrv|lpr|cupswrapper)$/i.test(j)) { v.kind = "driver"; return v }
        v.searchField = (bundle.kind === "flatpakref" ? j.split(".").pop() : j || (base.match(/^[a-z]{3,}/i) || [""])[0]).replace(/[-_](stable|desktop|client|bin|launcher)$/i, "").toLowerCase()
        return v
    }
    if (bundle && bundle.kind === "windows") v.kind = "windows"
    if (v.kind === "component") return v
    for (const p of programs) {
        const patterns = typeof p.file === "string" ? { [p.label]: p.file } : p.file || {}
        for (const n in patterns) if (new RegExp("^(" + patterns[n] + ")$", "i").test(base)) { v.program = p; v.label = n; return v }
    }
    // Printer or scanner driver: Brother, Epson, Canon, HP
    const word = base.match(/^[a-z]{3,}/i)
    if (word && !/^(setup|install|installer|update|download)$/i.test(word[0])) v.searchField = word[0].replace(/(setup|installer|install)$/i, "").toLowerCase()
    return v
}
