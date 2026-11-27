// Patches Alien Nations / Die Voelker (GOG) or Die Voelker Gold Edition
// (update 3.03, or the Flexbox release) on Windows XP (and every later Windows). Runs on the Windows Script Host
// that XP ships with (JScript 5.6, ADODB.Stream, MSXML), so it needs neither
// PowerShell nor Python. Same result as patch.ps1: a patched copy of the
// executable plus the proxy DLLs in the game's Bin folder; no original file
// is changed, and /uninstall removes everything a run created.
//
//   patch-xp.cmd
//   patch-xp.cmd /gamedir:"C:\Spiele\Alien Nations"
//   patch-xp.cmd /gamedir:"C:\DieVoelkerGold" /update:"D:\DvGeUpd303.exe" /cue:"D:\CD01.cue"
//
// Options (cscript style, /name or /name:value):
//   /gamedir:DIR   installed game (the folder with Bin and Data); the GOG
//                  version is found through the registry when omitted, the
//                  Gold Edition through %WINDIR%\DieVoelkerGold.ini
//   /edition:X     auto (default: finds out which version is installed, by
//                  SHA-256), gog, gold (update 3.03), flexbox (the Gold
//                  Edition's Flexbox release, dvge.exe of March 2001, needs no
//                  CD) or anygold (gold or flexbox; rip-music.cmd)
//   /update:FILE   Gold: DvGeUpd303.exe (or an installed dvge.exe 3.03)
//   /cue:FILE      Gold: CUE sheet (or CloneCD .ccd) of a CD image; its audio
//                  tracks are copied to Bin\music (with anrip.exe next to this
//                  script; without it only single-image CUE sheets, in memory)
//   /musiconly     with /cue: copy the music first and patch only when no
//                  patched game with music is there yet (rip-music.cmd)
//   /dlldir:DIR    folder with oggmm.dll, anvid.dll, annet.dll, antrace.dll
//                  (default: "dll" next to this script)
//   /nomusic       leave out the OGG/WAV music DLL (the game then plays the
//                  audio tracks of a CD in the drive itself)
//   /noview        leave out UI scale and zoom
//   /nonet         leave out TCP multiplayer (and what depends on it)
//   /shortcut      create a desktop shortcut
//   /uninstall     remove the files of an earlier run
//
// Written in ECMAScript 3 for JScript 5.6: no JSON object, no let, no
// Array.prototype.indexOf. The bottom of the file only runs under WSH, so
// tools/test_patch_xp.js can load the functions in Node and check them.

var DLLS = ["oggmm.dll", "anvid.dll", "annet.dll", "antrace.dll"];
var GOG_KEYS = [
    "HKLM\\SOFTWARE\\GOG.com\\Games\\1207658717\\path",
    "HKLM\\SOFTWARE\\Wow6432Node\\GOG.com\\Games\\1207658717\\path"
];

// ---------------------------------------------------------------- SHA-256

var SHA_K = [
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
];

function hex8(value) {
    var text = (value >>> 0).toString(16);
    while (text.length < 8) { text = "0" + text; }
    return text;
}

function repeat(text, count) {
    var parts = [];
    for (var i = 0; i < count; i++) { parts[i] = text; }
    return parts.join("");
}

// SHA-256 of the bytes given as a hex string (two digits per byte).
function sha256Hex(hex) {
    var length = hex.length / 2;
    var zeros = (64 - (length + 9) % 64) % 64;
    var bits = length * 8;
    var message = hex + "80" + repeat("00", zeros) +
        hex8(Math.floor(bits / 4294967296)) + hex8(bits % 4294967296);
    var h0 = 0x6a09e667, h1 = 0xbb67ae85, h2 = 0x3c6ef372, h3 = 0xa54ff53a;
    var h4 = 0x510e527f, h5 = 0x9b05688c, h6 = 0x1f83d9ab, h7 = 0x5be0cd19;
    var w = new Array(64);
    var a, b, c, d, e, f, g, h, i, t1, t2, x, y;
    for (var block = 0; block < message.length; block += 128) {
        for (i = 0; i < 16; i++) {
            w[i] = parseInt(message.substr(block + i * 8, 8), 16) | 0;
        }
        for (i = 16; i < 64; i++) {
            x = w[i - 15];
            y = w[i - 2];
            w[i] = (((x >>> 7) | (x << 25)) ^ ((x >>> 18) | (x << 14)) ^ (x >>> 3)) +
                w[i - 7] +
                (((y >>> 17) | (y << 15)) ^ ((y >>> 19) | (y << 13)) ^ (y >>> 10)) +
                w[i - 16] | 0;
        }
        a = h0; b = h1; c = h2; d = h3; e = h4; f = h5; g = h6; h = h7;
        for (i = 0; i < 64; i++) {
            t1 = h + (((e >>> 6) | (e << 26)) ^ ((e >>> 11) | (e << 21)) ^ ((e >>> 25) | (e << 7))) +
                ((e & f) ^ (~e & g)) + SHA_K[i] + w[i] | 0;
            t2 = (((a >>> 2) | (a << 30)) ^ ((a >>> 13) | (a << 19)) ^ ((a >>> 22) | (a << 10))) +
                ((a & b) ^ (a & c) ^ (b & c)) | 0;
            h = g; g = f; f = e; e = d + t1 | 0;
            d = c; c = b; b = a; a = t1 + t2 | 0;
        }
        h0 = h0 + a | 0; h1 = h1 + b | 0; h2 = h2 + c | 0; h3 = h3 + d | 0;
        h4 = h4 + e | 0; h5 = h5 + f | 0; h6 = h6 + g | 0; h7 = h7 + h | 0;
    }
    return hex8(h0) + hex8(h1) + hex8(h2) + hex8(h3) + hex8(h4) + hex8(h5) + hex8(h6) + hex8(h7);
}

// ---------------------------------------------------------------- edits

// edits.json is our own file; JScript 5.6 has no JSON object.
function parseEdits(text) {
    return eval("(" + text + ")");
}

function hasFeature(build, feature) {
    return Object.prototype.hasOwnProperty.call(build, feature);
}

// Copy of the executable (hex string) with the edits of the chosen features.
// Returns null when an edit lies outside the file.
function applyEdits(hex, build, features) {
    var size = hex.length / 2;
    for (var f = 0; f < features.length; f++) {
        var edits = build[features[f]];
        for (var i = 0; i < edits.length; i++) {
            var offset = edits[i][0];
            var bytes = String(edits[i][1]).toLowerCase();
            if (offset < 0 || offset + bytes.length / 2 > size) { return null; }
            hex = hex.substr(0, offset * 2) + bytes + hex.substr(offset * 2 + bytes.length);
        }
    }
    return hex;
}

// Which build a file is: the whole file, or the dvge.exe inside the updater.
// sizeOf(path) and readHex(path, offset, size) come from the caller, so this
// also runs in Node. Returns {build, hex} or {hash} of the unknown file.
function identify(edits, path, sizeOf, readHex, progress) {
    var size = sizeOf(path);
    var tries = [];
    var i;
    for (i = 0; i < edits.builds.length; i++) {
        if (edits.builds[i].size === size) { tries.push([0, size]); break; }
    }
    var inner = edits.updater;
    if (inner && size >= inner.offset + inner.size) { tries.push([inner.offset, inner.size]); }
    var lastHash = null;
    for (var t = 0; t < tries.length; t++) {
        var hex = readHex(path, tries[t][0], tries[t][1]);
        if (progress) { progress(); }
        var hash = sha256Hex(hex);
        lastHash = hash;
        for (i = 0; i < edits.builds.length; i++) {
            if (edits.builds[i].sha256 === hash) { return { build: edits.builds[i], hex: hex }; }
        }
    }
    return { hash: lastHash };
}

// ---------------------------------------------------------------- CUE sheet

// Audio tracks of a CUE sheet: [{number, start}] with start in sectors.
function parseCue(text) {
    var lines = text.split(/\r?\n/);
    var result = { image: null, tracks: [] };
    var number = 0, kind = "", m;
    for (var i = 0; i < lines.length; i++) {
        if ((m = /^\s*FILE\s+"(.+)"/i.exec(lines[i]))) {
            result.image = m[1];
        } else if ((m = /^\s*TRACK\s+(\d+)\s+(\S+)/i.exec(lines[i]))) {
            number = parseInt(m[1], 10);
            kind = m[2].toUpperCase();
        } else if ((m = /^\s*INDEX\s+0*1\s+(\d+):(\d+):(\d+)/i.exec(lines[i]))) {
            var start = (parseInt(m[1], 10) * 60 + parseInt(m[2], 10)) * 75 + parseInt(m[3], 10);
            result.tracks.push({ number: number, audio: kind === "AUDIO", start: start });
        }
    }
    return result;
}

function le32(value) {
    var text = hex8(value);
    return text.substr(6, 2) + text.substr(4, 2) + text.substr(2, 2) + text.substr(0, 2);
}

function le16(value) {
    return le32(value).substr(0, 4);
}

// 44-byte WAV header for CD audio (44.1 kHz, 16 bit, stereo).
function wavHeader(dataBytes) {
    return "52494646" + le32(36 + dataBytes) + "57415645666d7420" + le32(16) +
        le16(1) + le16(2) + le32(44100) + le32(176400) + le16(4) + le16(16) +
        "64617461" + le32(dataBytes);
}

// ---------------------------------------------------------------- Windows

var fso, shell, here;

function say(text) { WScript.Echo(text); }

function fail(text) {
    say("Error: " + text);
    WScript.Quit(1);
}

function newElement() {
    var doc = new ActiveXObject("Msxml2.DOMDocument");
    var element = doc.createElement("b");
    element.dataType = "bin.hex";
    return element;
}

function bytesToHex(bytes) {
    if (bytes === null || typeof bytes === "undefined") { return ""; }
    var element = newElement();
    element.nodeTypedValue = bytes;
    return String(element.text).toLowerCase();
}

function hexToBytes(hex) {
    var element = newElement();
    element.text = hex;
    return element.nodeTypedValue;
}

function fileSize(path) {
    return Number(fso.GetFile(path).Size);
}

function readHex(path, offset, size) {
    var stream = new ActiveXObject("ADODB.Stream");
    stream.Type = 1;
    stream.Open();
    try {
        stream.LoadFromFile(path);
        stream.Position = offset;
        return bytesToHex(stream.Read(size));
    } finally {
        stream.Close();
    }
}

function writeHex(path, hex) {
    var stream = new ActiveXObject("ADODB.Stream");
    stream.Type = 1;
    stream.Open();
    try {
        stream.Write(hexToBytes(hex));
        stream.SaveToFile(path, 2);
    } finally {
        stream.Close();
    }
}

function writeFailed(where, error) {
    fail("Could not write to " + where + " (" + error.message + ").\n" +
        "  Log in as an administrator, or install the game outside of Program Files.");
}

// The audio tracks of a CD image as folder\TrackNN.wav: with anrip.exe
// (reads in blocks, CUE with one or more files, CloneCD), otherwise in memory
// through ADODB.Stream (CUE with one image).
function exportCdMusic(cuePath, folder) {
    var ripper = fso.BuildPath(here, "anrip.exe");
    if (fso.FileExists(ripper)) {
        say("Copying the music from the CD image...");
        var command = "\"" + ripper + "\" \"" + cuePath + "\" \"" + folder + "\"";
        var job = shell.Exec(command), code;
        try {
            while (!job.StdOut.AtEndOfStream) { say(job.StdOut.ReadLine()); }
            while (job.Status === 0) { WScript.Sleep(50); }
            code = job.ExitCode;
        } catch (e) {
            // No output pipe (Wine's WSH): wait, then run it again with Run,
            // which reports the exit code.
            while (job.Status === 0) { WScript.Sleep(50); }
            code = shell.Run(command, 0, true);
        }
        if (code !== 0) { fail("Copying the music failed (anrip.exe, exit code " + code + ")."); }
        return;
    }
    say("Copying the music from the CD image (without anrip.exe: needs about as much free memory as the image is large)...");
    var cue = parseCue(fso.OpenTextFile(cuePath, 1).ReadAll());
    if (!cue.image) { fail("No FILE line in " + cuePath + "."); }
    var image = fso.BuildPath(fso.GetParentFolderName(cuePath), cue.image);
    if (!fso.FileExists(image)) { fail("The image of " + cuePath + " was not found: " + image); }
    if (!fso.FolderExists(folder)) { fso.CreateFolder(folder); }
    var sector = 2352;
    var source = new ActiveXObject("ADODB.Stream");
    source.Type = 1;
    source.Open();
    source.LoadFromFile(image);
    try {
        var total = Math.floor(source.Size / sector);
        for (var i = 0; i < cue.tracks.length; i++) {
            var track = cue.tracks[i];
            if (!track.audio) { continue; }
            var end = i + 1 < cue.tracks.length ? Math.min(cue.tracks[i + 1].start, total) : total;
            var bytes = (end - track.start) * sector;
            if (bytes <= 0) { continue; }
            var name = "Track" + (track.number < 10 ? "0" : "") + track.number + ".wav";
            var path = fso.BuildPath(folder, name);
            var out = new ActiveXObject("ADODB.Stream");
            out.Type = 1;
            out.Open();
            try {
                out.Write(hexToBytes(wavHeader(bytes)));
                source.Position = track.start * sector;
                source.CopyTo(out, bytes);
                out.SaveToFile(path, 2);
            } finally {
                out.Close();
            }
            say("  " + path);
        }
    } finally {
        source.Close();
    }
}

// /edition values and the builds of edits.json each accepts.
var EDITIONS = {
    auto: [],
    gog: ["GOG"],
    gold: ["Gold Edition 3.03"],
    flexbox: ["Gold Edition Flexbox"],
    anygold: ["Gold Edition 3.03", "Gold Edition Flexbox"]
};

function editionAccepts(edition, name) {
    var names = EDITIONS[edition];
    if (names.length === 0) { return true; }
    for (var i = 0; i < names.length; i++) {
        if (names[i] === name) { return true; }
    }
    return false;
}

// Gold names its folder in %WINDIR%\DieVoelkerGold.ini, spelled with an
// o-umlaut (HDDSearchPath).
function findGoldGame() {
    try {
        var ini = fso.BuildPath(shell.ExpandEnvironmentStrings("%WINDIR%"), "DieV\u00f6lkerGold.ini");
        if (!fso.FileExists(ini)) { return null; }
        var lines = fso.OpenTextFile(ini, 1).ReadAll().split(/\r?\n/);
        for (var i = 0; i < lines.length; i++) {
            var m = /^\s*HDDSearchPath\s*=\s*(.*?)\s*$/i.exec(lines[i]);
            if (!m || !m[1]) { continue; }
            var path = m[1].replace(/[\\\/]+$/, "");
            if (fso.FolderExists(fso.BuildPath(path, "Bin"))) { return path; }
        }
    } catch (e) { /* no or unreadable INI */ }
    return null;
}

// A patched executable in bin that already loads oggmm.dll, or null.
function patchedWithMusic(edits, bin) {
    if (!fso.FileExists(fso.BuildPath(bin, "oggmm.dll"))) { return null; }
    for (var i = 0; i < edits.builds.length; i++) {
        var build = edits.builds[i];
        var path = fso.BuildPath(bin, fso.GetBaseName(build.executable) + "-patched.exe");
        if (!fso.FileExists(path) || fileSize(path) !== build.size || !hasFeature(build, "audio")) { continue; }
        var edit = build.audio[0];
        var want = String(edit[1]).toLowerCase();
        if (readHex(path, edit[0], want.length / 2) === want) { return path; }
    }
    return null;
}

function findGogGame() {
    for (var i = 0; i < GOG_KEYS.length; i++) {
        try {
            var path = shell.RegRead(GOG_KEYS[i]);
            if (path && fso.FolderExists(path)) { return path; }
        } catch (e) { /* key missing */ }
    }
    return null;
}

// Options parsed from WScript.Arguments itself ("/name" or "/name:value";
// the value may contain further colons, as in C:\...).
var options = {};

function parseArguments(args) {
    for (var i = 0; i < args.length; i++) {
        var m = /^\/([A-Za-z]+)(?::([\s\S]*))?$/.exec(args[i]);
        if (!m) { return "Unexpected argument " + args[i] + "; use /gamedir:\"C:\\...\"."; }
        options[m[1].toLowerCase()] = typeof m[2] === "string" ? m[2] : "";
    }
    return null;
}

function named(name) {
    return Object.prototype.hasOwnProperty.call(options, name) ? options[name] : null;
}

function flag(name) {
    return named(name) !== null;
}

function ripMusic(cue, music) {
    if (!fso.FileExists(cue)) { fail("Not found: " + cue); }
    try {
        exportCdMusic(fso.GetAbsolutePathName(cue), music);
    } catch (error) {
        writeFailed(music, error);
    }
}

function main() {
    fso = new ActiveXObject("Scripting.FileSystemObject");
    shell = new ActiveXObject("WScript.Shell");
    here = fso.GetParentFolderName(WScript.ScriptFullName);
    var known = { gamedir: 1, edition: 1, update: 1, cue: 1, dlldir: 1, nomusic: 1, noview: 1,
        nonet: 1, shortcut: 1, uninstall: 1, musiconly: 1 };
    var i;
    var args = [];
    for (i = 0; i < WScript.Arguments.length; i++) { args.push(String(WScript.Arguments.Item(i))); }
    var problem = parseArguments(args);
    if (problem) { fail(problem); }
    for (var option in options) {
        if (!known[option]) { fail("Unknown option /" + option + " (see the top of patch-xp.js)."); }
    }

    var edition = (named("edition") || "auto").toLowerCase();
    if (!EDITIONS[edition]) { fail("/edition must be auto, gog, gold, flexbox or anygold."); }
    var cue = named("cue");
    if (cue !== null && !cue) { fail("/cue needs a file: /cue:\"D:\\CD01.cue\"."); }
    if (flag("musiconly") && (!cue || flag("nomusic"))) { fail("/musiconly needs /cue and no /nomusic."); }

    // ---- game folder ----
    var gameDir = named("gamedir");
    if (!gameDir) {
        if (edition !== "auto" && edition !== "gog") { gameDir = findGoldGame(); }
        else if (edition === "gog") { gameDir = findGogGame(); }
        else { gameDir = findGogGame() || findGoldGame(); }
    }
    if (!gameDir) { fail("Game folder not found; pass it with /gamedir:\"C:\\...\"."); }
    if (!fso.FolderExists(gameDir)) { fail("Folder not found: " + gameDir); }
    gameDir = fso.GetAbsolutePathName(gameDir);
    if (fso.GetFileName(gameDir).toLowerCase() === "bin") { gameDir = fso.GetParentFolderName(gameDir); }
    var bin = fso.BuildPath(gameDir, "Bin");
    if (!fso.FolderExists(bin)) { fail("No Bin folder in " + gameDir + "."); }

    if (flag("uninstall")) {
        var names = DLLS.concat(["AN-patched.exe", "AN-patched-debug.exe", "dvge-patched.exe", "dvge-patched-debug.exe"]);
        for (i = 0; i < names.length; i++) {
            var victim = fso.BuildPath(bin, names[i]);
            if (fso.FileExists(victim)) { fso.DeleteFile(victim); say("Removed " + victim); }
        }
        say("Done. Original files, settings and savegames were not touched.");
        return;
    }

    // ---- edits and executable ----
    var editsFile = null;
    var editCandidates = [fso.BuildPath(here, "edits.json"),
        fso.BuildPath(fso.BuildPath(fso.GetParentFolderName(here), "common"), "edits.json")];
    for (i = 0; i < editCandidates.length; i++) {
        if (fso.FileExists(editCandidates[i])) { editsFile = editCandidates[i]; break; }
    }
    if (!editsFile) { fail("edits.json not found next to this script."); }
    var edits = parseEdits(fso.OpenTextFile(editsFile, 1).ReadAll());

    // ---- music first (/musiconly) ----
    var music = fso.BuildPath(bin, "music");
    var ripped = false;
    if (flag("musiconly")) {
        ripMusic(cue, music);
        ripped = true;
        var ready = patchedWithMusic(edits, bin);
        if (ready) {
            say("Done. " + ready + " plays this music; start it as before.");
            return;
        }
        say("No patched game with music in " + bin + " yet; patching it now.");
    }
    var update = named("update");
    var candidates = [];
    if (update) { candidates.push(update); }
    if ((edition === "auto" || edition === "gog") && !update) { candidates.push(fso.BuildPath(bin, "AN.exe")); }
    if (edition !== "gog") {
        candidates.push(fso.BuildPath(bin, "dvge.exe"), fso.BuildPath(gameDir, "DvGeUpd303.exe"),
            fso.BuildPath(here, "DvGeUpd303.exe"));
    }
    var found = null, seen = [];
    for (i = 0; i < candidates.length && !found; i++) {
        var path = candidates[i];
        if (!fso.FileExists(path)) { continue; }
        path = fso.GetAbsolutePathName(path);
        say("Checking " + path + " (this can take a minute on an old PC)...");
        var result = identify(edits, path, fileSize, readHex, null);
        if (result.build && !editionAccepts(edition, result.build.name)) {
            seen.push(path + " (" + result.build.name + ", not /edition:" + edition + ")");
        } else if (result.build) {
            found = result;
            say("Found " + result.build.name + ": " + path);
        } else {
            seen.push(path + (result.hash ? " (SHA-256 " + result.hash + ")" : " (unknown size)"));
        }
    }
    if (!found) {
        var text = "No supported executable found.";
        for (i = 0; i < seen.length; i++) { text += "\n  Not supported: " + seen[i]; }
        text += "\n  Supported: the GOG AN.exe, dvge.exe 3.03 of the Gold Edition (pass DvGeUpd303.exe with /update)";
        text += "\n  and the dvge.exe of the Gold Edition's Flexbox release (March 2001).";
        if (ripped) { text += "\n  The music is already in " + music + "."; }
        fail(text);
    }
    var build = found.build;

    // ---- DLLs ----
    var source = named("dlldir");
    if (source) {
        if (!fso.FolderExists(source)) { fail("Folder not found: " + source); }
    } else {
        var folders = [fso.BuildPath(here, "dll"), fso.BuildPath(fso.GetParentFolderName(here), "patches")];
        for (i = 0; i < folders.length && !source; i++) {
            var complete = true;
            for (var j = 0; j < DLLS.length; j++) {
                if (!fso.FileExists(fso.BuildPath(folders[i], DLLS[j]))) { complete = false; }
            }
            if (complete) { source = folders[i]; }
        }
    }
    if (!source) { fail("The DLLs are missing: use the release package (folder dll), or pass /dlldir."); }
    for (i = 0; i < DLLS.length; i++) {
        if (!fso.FileExists(fso.BuildPath(source, DLLS[i]))) { fail(DLLS[i] + " not found in " + source + "."); }
    }

    // ---- write ----
    var features = ["base"];
    if (!flag("nomusic")) { features.push("audio"); }
    if (!flag("noview")) { features.push("view"); }
    if (!flag("nonet")) { features.push("net"); }
    for (i = 0; i < features.length; i++) {
        if (!hasFeature(build, features[i])) { fail("edits.json has no " + features[i] + " edits for " + build.name + "."); }
    }
    var stem = fso.GetBaseName(build.executable);
    var exe = fso.BuildPath(bin, stem + "-patched.exe");
    var debugExe = fso.BuildPath(bin, stem + "-patched-debug.exe");
    var patched = applyEdits(found.hex, build, features);
    var patchedDebug = applyEdits(found.hex, build, features.concat(["debug"]));
    if (patched === null || patchedDebug === null) { fail("edits.json does not fit " + build.name + "."); }
    try {
        writeHex(exe, patched);
        writeHex(debugExe, patchedDebug);
        for (i = 0; i < DLLS.length; i++) {
            fso.CopyFile(fso.BuildPath(source, DLLS[i]), fso.BuildPath(bin, DLLS[i]), true);
        }
        var saves = fso.BuildPath(gameDir, "savegames");
        if (!fso.FolderExists(saves)) { fso.CreateFolder(saves); }
    } catch (error) {
        writeFailed(bin, error);
    }
    say("Wrote " + exe);
    say("Wrote " + debugExe + " (writes log files for bug reports)");

    if (cue && !ripped) {
        ripMusic(cue, music);
    } else if (ripped) {
        say("The music is in " + music + ".");
    } else if (!flag("nomusic") && !fso.FolderExists(music)) {
        say("Note: no Bin\\music folder; the game will be without music.");
        say("  Gold: pass /cue:CD01.cue, or run again with /nomusic to play the music from the CD in the drive.");
    }

    if (flag("shortcut")) {
        var link = shell.CreateShortcut(fso.BuildPath(shell.SpecialFolders("Desktop"), "Alien Nations (patched).lnk"));
        link.TargetPath = exe;
        link.WorkingDirectory = bin;
        link.IconLocation = fso.BuildPath(bin, build.executable);
        link.Save();
        say("Created a desktop shortcut.");
    }
    say("Done. Start " + exe + ".");
    if (!flag("nonet")) {
        say("The Windows Firewall (XP SP2 and later) asks on the first multiplayer game; allow it for LAN games.");
    }
    if (build.name === "Gold Edition 3.03") {
        say("Gold 3.03 checks for its original CD when a game starts (this patch does not change that).");
    }
    if (build.name === "Gold Edition Flexbox") {
        say("Flexbox release: no CD needed.");
    }
}

if (typeof WScript !== "undefined") {
    main();
}
