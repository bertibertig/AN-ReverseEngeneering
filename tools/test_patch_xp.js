// Checks the logic of windows/patch-xp.js in Node (the Windows parts need
// WSH and are run by tools/test_patch_xp.sh under Wine):
//   node tools/test_patch_xp.js [AN.exe] [DvGeUpd303.exe] [Flexbox dvge.exe]
// SHA-256 against known vectors and Node's crypto, CUE parsing, the WAV
// header, and - for every executable given - identification and all
// feature combinations against an independent byte-wise application of
// common/edits.json.
"use strict";
const fs = require("fs");
const path = require("path");
const vm = require("vm");
const crypto = require("crypto");

const repo = path.resolve(__dirname, "..");
const context = {};
vm.createContext(context);
vm.runInContext(fs.readFileSync(path.join(repo, "windows/patch-xp.js"), "latin1"), context);
const edits = context.parseEdits(fs.readFileSync(path.join(repo, "common/edits.json"), "utf8"));

let failures = 0;
function check(ok, name) {
    console.log((ok ? "ok   " : "FAIL ") + name);
    if (!ok) failures++;
}

const sha = (buffer) => crypto.createHash("sha256").update(buffer).digest("hex");
check(context.sha256Hex("") === sha(Buffer.alloc(0)), "sha256 of nothing");
check(context.sha256Hex("616263") === "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256 abc");
for (const length of [55, 56, 63, 64, 65, 119, 1000]) {
    const data = crypto.randomBytes(length);
    check(context.sha256Hex(data.toString("hex")) === sha(data), "sha256 of " + length + " random bytes");
}

const header = Buffer.from(context.wavHeader(1234), "hex");
check(header.length === 44 && header.toString("latin1", 0, 4) === "RIFF" &&
    header.readUInt32LE(4) === 36 + 1234 && header.readUInt32LE(40) === 1234 &&
    header.readUInt16LE(22) === 2 && header.readUInt32LE(24) === 44100, "WAV header");

const cue = context.parseCue('FILE "CD01.img" BINARY\r\n  TRACK 01 MODE1/2352\r\n    INDEX 01 00:00:00\r\n' +
    '  TRACK 02 AUDIO\r\n    INDEX 00 10:00:00\r\n    INDEX 01 10:02:00\r\n  TRACK 03 AUDIO\r\n    INDEX 01 12:00:05\r\n');
check(cue.image === "CD01.img" && cue.tracks.length === 3 && !cue.tracks[0].audio &&
    cue.tracks[1].audio && cue.tracks[1].number === 2 && cue.tracks[1].start === (10 * 60 + 2) * 75 &&
    cue.tracks[2].start === 12 * 60 * 75 + 5, "CUE sheet");

{
    // The executable inside an updater (Gold: dvge.exe in DvGeUpd303.exe).
    const updater = crypto.randomBytes(3000);
    const inner = updater.subarray(700, 1900);
    const fake = { updater: { offset: 700, size: 1200 },
        builds: [{ name: "fake", sha256: sha(inner), size: 1200, base: [] }] };
    const found = context.identify(fake, "x", () => updater.length,
        (p, offset, size) => updater.subarray(offset, offset + size).toString("hex"), null);
    check(found.build === fake.builds[0] && found.hex === inner.toString("hex"), "executable inside an updater");
    const unknown = context.identify(fake, "x", () => 500, () => "", null);
    check(!unknown.build && unknown.hash === null, "file of unknown size is not read");
}

function expected(original, build, features) {
    const data = Buffer.from(original);
    for (const feature of features) {
        for (const [offset, hex] of build[feature]) Buffer.from(hex, "hex").copy(data, offset);
    }
    return data.toString("hex");
}

const combos = [];
for (let mask = 0; mask < 16; mask++) {
    const features = ["base"];
    ["audio", "view", "net", "debug"].forEach((f, i) => { if (mask & (1 << i)) features.push(f); });
    combos.push(features);
}

// /edition: which builds each value accepts.
const editionCases = [
    ["auto", "GOG", true], ["auto", "Gold Edition Flexbox", true],
    ["gog", "GOG", true], ["gog", "Gold Edition 3.03", false],
    ["gold", "Gold Edition 3.03", true], ["gold", "Gold Edition Flexbox", false],
    ["flexbox", "Gold Edition Flexbox", true], ["flexbox", "Gold Edition 3.03", false], ["flexbox", "GOG", false],
    ["anygold", "Gold Edition 3.03", true], ["anygold", "Gold Edition Flexbox", true], ["anygold", "GOG", false],
];
for (const [edition, name, expected] of editionCases) {
    check(context.editionAccepts(edition, name) === expected, `/edition:${edition} ${expected ? "accepts" : "refuses"} ${name}`);
}
check(edits.builds.some((b) => b.name === "Gold Edition Flexbox"), "edits.json has the Flexbox build");

for (const file of process.argv.slice(2)) {
    if (!fs.existsSync(file)) { check(false, "exists: " + file); continue; }
    const whole = fs.readFileSync(file);
    const result = context.identify(edits, file, (p) => fs.statSync(p).size,
        (p, offset, size) => fs.readFileSync(p).subarray(offset, offset + size).toString("hex"), null);
    check(Boolean(result.build), "identify " + path.basename(file) + (result.build ? " as " + result.build.name : ""));
    if (!result.build) continue;
    const original = Buffer.from(result.hex, "hex");
    check(sha(original) === result.build.sha256 && original.length === result.build.size, "  executable bytes");
    for (const features of combos) {
        const got = context.applyEdits(result.hex, result.build, features);
        check(got === expected(original, result.build, features), "  " + features.join("+"));
    }
    check(whole.length > 0, "  file read");

    // patchedWithMusic: which patched executable already loads oggmm.dll.
    const files = {};
    const stem = result.build.executable.replace(/\.exe$/i, "");
    context.fso = {
        FileExists: (p) => Object.prototype.hasOwnProperty.call(files, p),
        BuildPath: (a, b) => a + "\\" + b,
        GetBaseName: (p) => p.replace(/\.[^.]*$/, ""),
    };
    context.fileSize = (p) => files[p].length / 2;
    context.readHex = (p, offset, size) => files[p].substr(offset * 2, size * 2);
    const exe = "Bin\\" + stem + "-patched.exe";
    files[exe] = context.applyEdits(result.hex, result.build, ["base", "audio", "view"]);
    check(context.patchedWithMusic(edits, "Bin") === null, "  no oggmm.dll: not ready");
    files["Bin\\oggmm.dll"] = "00";
    check(context.patchedWithMusic(edits, "Bin") === exe, "  patched with music: ready");
    files[exe] = context.applyEdits(result.hex, result.build, ["base", "view"]);
    check(context.patchedWithMusic(edits, "Bin") === null, "  patched without music: not ready");
}

console.log(failures + " failure(s)");
process.exit(failures ? 1 : 0);
