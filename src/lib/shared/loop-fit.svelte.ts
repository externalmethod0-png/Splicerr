import type { SampleAsset, ChordType, Key } from "$lib/splice/types"

import { SoundTouch, SimpleFilter, WebAudioBufferSource } from "soundtouchjs"

import { config } from "$lib/shared/config.svelte"
import { keys } from "$lib/shared/store.svelte"
import { getLoopFitContext } from "../../shims/native-bridge"

export interface LoopFitSelection {
    chordType: ChordType | null
    key: Key
}

export interface LoopFitRenderPlan {
    mode: "basic" | "fit_loops"
    pitchSemitones: number
    suffix: string
    targetChordType: ChordType | null
    targetKey: Key | null
    targetTempoBpm: number | null
    tempoRatio: number
}

export const loopFitKeyDialog = $state({
    confidence: 0,
    error: "",
    open: false,
    pendingProjectKey: null as string | null,
    projectPath: null as string | null,
    resolve: null as ((value: LoopFitSelection | null) => void) | null,
    selectedChordType: null as ChordType | null,
    selectedKey: null as Key | null,
    source: "",
    suggestedChordType: null as ChordType | null,
    suggestedKey: null as Key | null,
})

const keyOverrideCache = new Map<string, LoopFitSelection>()

const MIN_AUTO_KEY_CONFIDENCE = 0.22
const MIN_AUTO_KEY_NOTE_COUNT = 6
const SOUND_TOUCH_BLOCK_SIZE = 4096

const keyIndexMap = new Map(keys.map((key, index) => [key.toUpperCase(), index]))

type BufferLike = {
    getChannelData: (channelIndex: number) => Float32Array
    numberOfChannels: number
}

function normalizeKeyName(value: string | null | undefined): Key | null {
    const normalized = value?.trim().toUpperCase()
    if (!normalized) {
        return null
    }

    if (keyIndexMap.has(normalized)) {
        return normalized as Key
    }

    const flatMap: Record<string, Key> = {
        DB: "C#",
        EB: "D#",
        GB: "F#",
        AB: "G#",
        BB: "A#",
    }

    return flatMap[normalized] ?? null
}

function normalizeChordType(value: string | null | undefined): ChordType | null {
    const normalized = value?.trim().toLowerCase()
    if (normalized === "major" || normalized === "maj") {
        return "major"
    }

    if (normalized === "minor" || normalized === "min") {
        return "minor"
    }

    return null
}

function buildProjectKeyCacheKey(projectPath: string | null | undefined) {
    return projectPath?.trim().toLowerCase() || "__active_project__"
}

function isAutoDetectedKeyReliable(context: Awaited<ReturnType<typeof getLoopFitContext>>) {
    if (!context?.key) {
        return false
    }

    return (
        context.confidence >= MIN_AUTO_KEY_CONFIDENCE &&
        context.noteCount >= MIN_AUTO_KEY_NOTE_COUNT
    )
}

function formatProjectKeyLabel(
    key: Key | null,
    chordType: ChordType | null,
    confidence: number,
) {
    if (!key) {
        return "No project key detected"
    }

    const suffix = chordType ? ` ${chordType}` : ""
    const confidencePercent = Math.round(confidence * 100)
    return `${key}${suffix} (${confidencePercent}% confidence)`
}

export function cancelLoopFitKeyPrompt() {
    const resolver = loopFitKeyDialog.resolve
    loopFitKeyDialog.open = false
    loopFitKeyDialog.resolve = null
    loopFitKeyDialog.error = ""
    if (resolver) {
        resolver(null)
    }
}

export function confirmLoopFitKeyPrompt() {
    if (!loopFitKeyDialog.selectedKey || !loopFitKeyDialog.resolve) {
        loopFitKeyDialog.error = "Choose a target key before continuing."
        return
    }

    const selection: LoopFitSelection = {
        chordType: loopFitKeyDialog.selectedChordType,
        key: loopFitKeyDialog.selectedKey,
    }

    keyOverrideCache.set(
        buildProjectKeyCacheKey(loopFitKeyDialog.projectPath),
        selection,
    )

    const resolver = loopFitKeyDialog.resolve
    loopFitKeyDialog.open = false
    loopFitKeyDialog.resolve = null
    loopFitKeyDialog.error = ""
    resolver(selection)
}

async function requestLoopFitKeySelection(
    context: Awaited<ReturnType<typeof getLoopFitContext>>,
): Promise<LoopFitSelection | null> {
    const cachedOverride = keyOverrideCache.get(
        buildProjectKeyCacheKey(context?.projectPath),
    )
    if (cachedOverride) {
        return cachedOverride
    }

    return await new Promise<LoopFitSelection | null>((resolve) => {
        loopFitKeyDialog.projectPath = context?.projectPath ?? null
        loopFitKeyDialog.pendingProjectKey = formatProjectKeyLabel(
            normalizeKeyName(context?.key),
            normalizeChordType(context?.chordType),
            context?.confidence ?? 0,
        )
        loopFitKeyDialog.confidence = context?.confidence ?? 0
        loopFitKeyDialog.source = context?.source ?? "none"
        loopFitKeyDialog.suggestedKey = normalizeKeyName(context?.key)
        loopFitKeyDialog.suggestedChordType = normalizeChordType(
            context?.chordType,
        )
        loopFitKeyDialog.selectedKey = normalizeKeyName(context?.key)
        loopFitKeyDialog.selectedChordType = normalizeChordType(
            context?.chordType,
        )
        loopFitKeyDialog.error = ""
        loopFitKeyDialog.resolve = resolve
        loopFitKeyDialog.open = true
    })
}

function normalizeSemitoneDelta(delta: number) {
    const wrapped = ((delta % 12) + 12) % 12
    return wrapped > 6 ? wrapped - 12 : wrapped
}

function getPitchShiftSemitones(sourceKey: Key, targetKey: Key) {
    const sourceIndex = keyIndexMap.get(sourceKey.toUpperCase())
    const targetIndex = keyIndexMap.get(targetKey.toUpperCase())

    if (sourceIndex == null || targetIndex == null) {
        return 0
    }

    return normalizeSemitoneDelta(targetIndex - sourceIndex)
}

function buildLoopFitSuffix(
    tempoBpm: number | null,
    targetKey: Key | null,
    chordType: ChordType | null,
) {
    const parts = ["reasounds-fit"]

    if (tempoBpm && Number.isFinite(tempoBpm)) {
        parts.push(`${Math.round(tempoBpm)}bpm`)
    }

    if (targetKey) {
        parts.push(targetKey.replace("#", "s"))
    }

    if (chordType) {
        parts.push(chordType)
    }

    return `__${parts.join("_")}`
}

export async function buildLoopFitRenderPlan(
    sampleAsset: SampleAsset,
): Promise<LoopFitRenderPlan> {
    if (config.download_mode !== "fit_loops") {
        return {
            mode: "basic",
            pitchSemitones: 0,
            suffix: "",
            targetChordType: null,
            targetKey: null,
            targetTempoBpm: null,
            tempoRatio: 1,
        }
    }

    if (sampleAsset.asset_category_slug !== "loop") {
        return {
            mode: "basic",
            pitchSemitones: 0,
            suffix: "",
            targetChordType: null,
            targetKey: null,
            targetTempoBpm: null,
            tempoRatio: 1,
        }
    }

    const sourceKey = normalizeKeyName(sampleAsset.key)
    const sourceTempoBpm =
        typeof sampleAsset.bpm === "number" && sampleAsset.bpm > 0
            ? sampleAsset.bpm
            : null

    if (!sourceKey || !sourceTempoBpm) {
        return {
            mode: "basic",
            pitchSemitones: 0,
            suffix: "",
            targetChordType: null,
            targetKey: null,
            targetTempoBpm: null,
            tempoRatio: 1,
        }
    }

    const context = await getLoopFitContext()
    if (!context?.tempoBpm || context.tempoBpm <= 0) {
        throw new Error("ReaSounds could not read the current project tempo.")
    }

    let targetKey = normalizeKeyName(context.key)
    let targetChordType = normalizeChordType(context.chordType)

    if (!isAutoDetectedKeyReliable(context)) {
        const manualSelection = await requestLoopFitKeySelection(context)
        if (!manualSelection) {
            throw new Error("Loop fit was cancelled because no target key was chosen.")
        }

        targetKey = manualSelection.key
        targetChordType = manualSelection.chordType
    }

    const pitchSemitones = targetKey
        ? getPitchShiftSemitones(sourceKey, targetKey)
        : 0

    return {
        mode: "fit_loops",
        pitchSemitones,
        suffix: buildLoopFitSuffix(
            context.tempoBpm,
            targetKey,
            targetChordType,
        ),
        targetChordType,
        targetKey,
        targetTempoBpm: context.tempoBpm,
        tempoRatio: context.tempoBpm / sourceTempoBpm,
    }
}

function concatChannelChunks(chunks: Float32Array[], totalLength: number) {
    const result = new Float32Array(totalLength)
    let offset = 0

    for (const chunk of chunks) {
        result.set(chunk, offset)
        offset += chunk.length
    }

    return result
}

function buildBufferLike(channels: Float32Array[]): BufferLike {
    return {
        getChannelData(channelIndex: number) {
            return channels[channelIndex] ?? channels[0]
        },
        numberOfChannels: channels.length,
    }
}

export function renderLoopFitAudio(
    channels: Float32Array[],
    tempoRatio: number,
    pitchSemitones: number,
) {
    if (
        channels.length === 0 ||
        (!Number.isFinite(tempoRatio) || tempoRatio <= 0) ||
        (Math.abs(tempoRatio - 1) < 0.0001 &&
            Math.abs(pitchSemitones) < 0.0001)
    ) {
        return channels
    }

    const soundTouch = new SoundTouch()
    soundTouch.tempo = tempoRatio
    soundTouch.pitchSemitones = pitchSemitones

    const filter = new SimpleFilter(
        new WebAudioBufferSource(buildBufferLike(channels)),
        soundTouch,
    )

    const leftChunks: Float32Array[] = []
    const rightChunks: Float32Array[] = []
    let totalFrames = 0

    while (true) {
        const block = new Float32Array(SOUND_TOUCH_BLOCK_SIZE * 2)
        const extractedFrames = filter.extract(block, SOUND_TOUCH_BLOCK_SIZE)

        if (extractedFrames <= 0) {
            break
        }

        const left = new Float32Array(extractedFrames)
        const right = new Float32Array(extractedFrames)

        for (let frameIndex = 0; frameIndex < extractedFrames; frameIndex += 1) {
            left[frameIndex] = block[frameIndex * 2]
            right[frameIndex] = block[frameIndex * 2 + 1]
        }

        leftChunks.push(left)
        rightChunks.push(right)
        totalFrames += extractedFrames
    }

    if (totalFrames === 0) {
        return channels
    }

    if (channels.length === 1) {
        return [concatChannelChunks(leftChunks, totalFrames)]
    }

    return [
        concatChannelChunks(leftChunks, totalFrames),
        concatChannelChunks(rightChunks, totalFrames),
    ]
}
