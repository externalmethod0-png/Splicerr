import test from "node:test"
import assert from "node:assert/strict"

import {
    appendUniqueItemsByUuid,
    clampBpmValue,
    createSingleBpmState,
    dedupeItemsByUuid,
    getBpmPresentationState,
    resolveAssetFetchPlan,
    shouldForceDescendingOrder,
} from "../src/lib/shared/release-logic.ts"
import {
    buildPackCoverRelativePath,
    buildSampleRelativePath,
} from "../src/lib/shared/file-paths.ts"
import {
    buildLoopFitSuffix,
    getPitchShiftSemitones,
    isAutoDetectedKeyReliable,
    resolveFittedFrameCount,
    resolveTempoRatio,
    shouldFitTempo,
} from "../src/lib/shared/loop-fit-math.ts"
import { renderLoopFitAudio } from "../src/lib/shared/loop-fit-render.ts"

test("desc-only sorts are forced to DESC", () => {
    assert.equal(shouldForceDescendingOrder("random"), true)
    assert.equal(shouldForceDescendingOrder("relevance"), true)
    assert.equal(shouldForceDescendingOrder("bpm"), false)
    assert.equal(shouldForceDescendingOrder("duration"), false)
})

test("new query resets requested page to 1", () => {
    assert.deepEqual(resolveAssetFetchPlan("old", "new", 7), {
        isNewQuery: true,
        requestedPage: 1,
        storedPage: 1,
    })
})

test("same query keeps current page for pagination", () => {
    assert.deepEqual(resolveAssetFetchPlan("same", "same", 4), {
        isNewQuery: false,
        requestedPage: 4,
        storedPage: 4,
    })
})

test("dedupeItemsByUuid preserves first occurrence order", () => {
    assert.deepEqual(
        dedupeItemsByUuid([
            { uuid: "a", value: 1 },
            { uuid: "b", value: 2 },
            { uuid: "a", value: 3 },
            { uuid: "c", value: 4 },
        ]),
        [
            { uuid: "a", value: 1 },
            { uuid: "b", value: 2 },
            { uuid: "c", value: 4 },
        ]
    )
})

test("appendUniqueItemsByUuid only appends unseen ids", () => {
    assert.deepEqual(
        appendUniqueItemsByUuid(
            [
                { uuid: "a", value: 1 },
                { uuid: "b", value: 2 },
            ],
            [
                { uuid: "b", value: 3 },
                { uuid: "c", value: 4 },
                { uuid: "d", value: 5 },
            ]
        ),
        [
            { uuid: "c", value: 4 },
            { uuid: "d", value: 5 },
        ]
    )
})

test("clampBpmValue respects configured BPM bounds", () => {
    assert.equal(clampBpmValue(20, 40, 200), 40)
    assert.equal(clampBpmValue(120, 40, 200), 120)
    assert.equal(clampBpmValue(260, 40, 200), 200)
})

test("createSingleBpmState keeps text and range in sync", () => {
    assert.deepEqual(createSingleBpmState(32, 40, 200), {
        inputRange: [40, 40],
        inputText: "40",
    })

    assert.deepEqual(createSingleBpmState(135, 40, 200), {
        inputRange: [135, 135],
        inputText: "135",
    })
})

test("getBpmPresentationState reflects single BPM values", () => {
    assert.deepEqual(
        getBpmPresentationState({
            bpm: "128",
            defaultRange: [100, 120],
            maxBpm: null,
            minBpm: null,
            open: false,
        }),
        {
            inputRange: [128, 128],
            inputText: "128",
        }
    )
})

test("getBpmPresentationState reflects BPM ranges", () => {
    assert.deepEqual(
        getBpmPresentationState({
            bpm: null,
            defaultRange: [100, 120],
            maxBpm: 140,
            minBpm: 90,
            open: false,
        }),
        {
            inputRange: [90, 140],
            inputText: "90 - 140",
        }
    )
})

test("getBpmPresentationState clears text when closed without BPM filter", () => {
    assert.deepEqual(
        getBpmPresentationState({
            bpm: null,
            defaultRange: [100, 120],
            maxBpm: null,
            minBpm: null,
            open: false,
        }),
        {
            inputRange: [100, 120],
            inputText: "",
        }
    )
})

test("getBpmPresentationState keeps current typing untouched while open", () => {
    assert.equal(
        getBpmPresentationState({
            bpm: null,
            defaultRange: [100, 120],
            maxBpm: null,
            minBpm: null,
            open: true,
        }),
        null
    )
})

test("sample paths stay inside the pack folder and use stable ids", () => {
    const relativePath = buildSampleRelativePath(
        {
            name: "../Shared Pack",
            uuid: "pack-123",
        },
        {
            name: "..\\..\\Kick 01.mp3",
            uuid: "sample-456",
        },
        "__splicerr-fit_120bpm_C_major"
    )

    assert.equal(
        relativePath,
        "Shared Pack__pack-123/Kick 01__sample-456__splicerr-fit_120bpm_C_major.wav"
    )
    assert.equal(relativePath.includes(".."), false)
    assert.equal(relativePath.includes("\\"), false)
})

function buildTestLoop(frameCount: number, channelCount = 2) {
    return Array.from({ length: channelCount }, (_unused, channelIndex) => {
        const channel = new Float32Array(frameCount)

        for (let frame = 0; frame < frameCount; frame += 1) {
            channel[frame] =
                Math.sin((frame / 44100) * 2 * Math.PI * (220 + channelIndex * 110)) *
                0.5
        }

        return channel
    })
}

test("tempo fitting is independent of key metadata", () => {
    // A 128 BPM drum loop dropped into a 140 BPM project has no key at all; the
    // tempo ratio still has to be applied.
    assert.equal(resolveTempoRatio(140, 128), 140 / 128)
    assert.equal(shouldFitTempo(resolveTempoRatio(140, 128)), true)
    assert.equal(shouldFitTempo(resolveTempoRatio(120, 120)), false)
    assert.equal(shouldFitTempo(resolveTempoRatio(null, 128)), false)
})

test("beat-aligned loops are fitted to an exact bar length", () => {
    const sampleRate = 44100
    // 4 bars of 4/4 at 128 BPM = 16 beats.
    const sourceFrames = Math.round((sampleRate * 60 * 16) / 128)

    assert.equal(
        resolveFittedFrameCount({
            projectTempoBpm: 140,
            sampleRate,
            sourceFrames,
            sourceTempoBpm: 128,
        }),
        Math.round((sampleRate * 60 * 16) / 140),
    )
})

test("millisecond rounding in preview length does not break the beat snap", () => {
    const sampleRate = 44100
    const exactFrames = Math.round((sampleRate * 60 * 16) / 128)

    assert.equal(
        resolveFittedFrameCount({
            projectTempoBpm: 140,
            sampleRate,
            // MP3 padding / ms-rounded duration leaves the preview slightly long.
            sourceFrames: exactFrames + 400,
            sourceTempoBpm: 128,
        }),
        Math.round((sampleRate * 60 * 16) / 140),
    )
})

test("loops that are not beat aligned fall back to plain ratio scaling", () => {
    const sampleRate = 44100
    // 7.5 beats at 128 BPM: half a beat away from the grid in either direction.
    const sourceFrames = Math.round((sampleRate * 60 * 7.5) / 128)

    assert.equal(
        resolveFittedFrameCount({
            projectTempoBpm: 140,
            sampleRate,
            sourceFrames,
            sourceTempoBpm: 128,
        }),
        Math.round((sourceFrames * 128) / 140),
    )
})

test("rendered loop length matches the fitted grid length exactly", () => {
    const sampleRate = 44100
    const sourceFrames = Math.round((sampleRate * 60 * 8) / 120)
    const channels = buildTestLoop(sourceFrames)
    const targetFrameCount = resolveFittedFrameCount({
        projectTempoBpm: 145,
        sampleRate,
        sourceFrames,
        sourceTempoBpm: 120,
    })

    const rendered = renderLoopFitAudio(channels, {
        pitchSemitones: 0,
        targetFrameCount,
        tempoRatio: resolveTempoRatio(145, 120),
    })

    assert.equal(rendered.length, 2)
    assert.equal(rendered[0].length, targetFrameCount)
    assert.equal(rendered[1].length, targetFrameCount)
})

test("the stretched loop keeps audio all the way to its final frame", () => {
    const sampleRate = 44100
    const sourceFrames = Math.round((sampleRate * 60 * 8) / 120)
    const channels = buildTestLoop(sourceFrames, 1)
    const tempoRatio = resolveTempoRatio(145, 120)
    const targetFrameCount = resolveFittedFrameCount({
        projectTempoBpm: 145,
        sampleRate,
        sourceFrames,
        sourceTempoBpm: 120,
    })

    const rendered = renderLoopFitAudio(channels, {
        pitchSemitones: 0,
        targetFrameCount,
        tempoRatio,
    })

    const tail = rendered[0].subarray(rendered[0].length - 2000)
    const peak = tail.reduce((max, value) => Math.max(max, Math.abs(value)), 0)

    assert.equal(Number.isFinite(peak), true)
    assert.equal(peak > 0.05, true)
})

test("mono loops stay mono after fitting", () => {
    const sampleRate = 44100
    const sourceFrames = Math.round((sampleRate * 60 * 4) / 100)
    const rendered = renderLoopFitAudio(buildTestLoop(sourceFrames, 1), {
        pitchSemitones: 0,
        targetFrameCount: Math.round((sampleRate * 60 * 4) / 128),
        tempoRatio: resolveTempoRatio(128, 100),
    })

    assert.equal(rendered.length, 1)
    assert.equal(rendered[0].length, Math.round((sampleRate * 60 * 4) / 128))
})

test("auto key detection needs both confidence and enough notes", () => {
    assert.equal(
        isAutoDetectedKeyReliable({ confidence: 0.5, key: "C", noteCount: 24 }),
        true,
    )
    assert.equal(
        isAutoDetectedKeyReliable({ confidence: 0.5, key: null, noteCount: 24 }),
        false,
    )
    assert.equal(
        isAutoDetectedKeyReliable({ confidence: 0.05, key: "C", noteCount: 24 }),
        false,
    )
    assert.equal(
        isAutoDetectedKeyReliable({ confidence: 0.5, key: "C", noteCount: 2 }),
        false,
    )
})

test("pitch shifts take the shortest path around the octave", () => {
    assert.equal(getPitchShiftSemitones("C", "B"), -1)
    assert.equal(getPitchShiftSemitones("C", "C#"), 1)
    assert.equal(getPitchShiftSemitones("A", "A"), 0)
    assert.equal(getPitchShiftSemitones("C", "Db"), 1)
    assert.equal(getPitchShiftSemitones(null, "C"), 0)
})

test("file suffix only advertises the transforms that were applied", () => {
    assert.equal(
        buildLoopFitSuffix({
            fitKey: false,
            fitTempo: true,
            targetChordType: "minor",
            targetKey: "C#",
            tempoBpm: 140,
        }),
        "__splicerr-fit_140bpm",
    )

    assert.equal(
        buildLoopFitSuffix({
            fitKey: true,
            fitTempo: true,
            targetChordType: "minor",
            targetKey: "C#",
            tempoBpm: 140,
        }),
        "__splicerr-fit_140bpm_Cs_minor",
    )

    assert.equal(
        buildLoopFitSuffix({
            fitKey: false,
            fitTempo: false,
            targetChordType: null,
            targetKey: null,
            tempoBpm: null,
        }),
        "",
    )
})

test("pack cover paths do not collide for packs with the same display name", () => {
    assert.notEqual(
        buildPackCoverRelativePath({
            name: "Same Pack",
            uuid: "pack-a",
        }),
        buildPackCoverRelativePath({
            name: "Same Pack",
            uuid: "pack-b",
        })
    )
})
