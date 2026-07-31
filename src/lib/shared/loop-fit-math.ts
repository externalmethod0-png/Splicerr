// Pure loop-fit math shared by the runtime module and the test suite.
// Kept free of Svelte runes so `node --test` can import it directly.

export const PITCH_CLASS_NAMES = [
    "C",
    "C#",
    "D",
    "D#",
    "E",
    "F",
    "F#",
    "G",
    "G#",
    "A",
    "A#",
    "B",
] as const

export type PitchClassName = (typeof PITCH_CLASS_NAMES)[number]
export type LoopFitChordType = "major" | "minor"

// Tempo ratios closer to 1 than this are inaudible and not worth resampling.
export const MIN_TEMPO_FIT_RATIO_DELTA = 0.001

// A decoded preview rarely lands on an exact beat boundary: MP3 encoder padding
// and millisecond-rounded duration metadata both shift it slightly. Loops whose
// length is within this many beats of a whole beat are snapped to the grid.
export const BEAT_SNAP_TOLERANCE_BEATS = 0.08

export const MIN_AUTO_KEY_CONFIDENCE = 0.22
export const MIN_AUTO_KEY_NOTE_COUNT = 6

const FLAT_KEY_ALIASES: Record<string, PitchClassName> = {
    DB: "C#",
    EB: "D#",
    GB: "F#",
    AB: "G#",
    BB: "A#",
}

const pitchClassIndexes = new Map(
    PITCH_CLASS_NAMES.map((name, index) => [name as string, index]),
)

export function normalizeKeyName(
    value: string | null | undefined,
): PitchClassName | null {
    const normalized = value?.trim().toUpperCase()
    if (!normalized) {
        return null
    }

    if (pitchClassIndexes.has(normalized)) {
        return normalized as PitchClassName
    }

    return FLAT_KEY_ALIASES[normalized] ?? null
}

export function normalizeChordType(
    value: string | null | undefined,
): LoopFitChordType | null {
    const normalized = value?.trim().toLowerCase()
    if (normalized === "major" || normalized === "maj") {
        return "major"
    }

    if (normalized === "minor" || normalized === "min") {
        return "minor"
    }

    return null
}

export function normalizeSemitoneDelta(delta: number) {
    const wrapped = ((delta % 12) + 12) % 12
    return wrapped > 6 ? wrapped - 12 : wrapped
}

export function getPitchShiftSemitones(
    sourceKey: string | null | undefined,
    targetKey: string | null | undefined,
) {
    const source = normalizeKeyName(sourceKey)
    const target = normalizeKeyName(targetKey)

    if (!source || !target) {
        return 0
    }

    const sourceIndex = pitchClassIndexes.get(source)
    const targetIndex = pitchClassIndexes.get(target)

    if (sourceIndex == null || targetIndex == null) {
        return 0
    }

    return normalizeSemitoneDelta(targetIndex - sourceIndex)
}

export function normalizeTempoBpm(value: number | null | undefined) {
    return typeof value === "number" && Number.isFinite(value) && value > 0
        ? value
        : null
}

export function resolveTempoRatio(
    projectTempoBpm: number | null | undefined,
    sourceTempoBpm: number | null | undefined,
) {
    const project = normalizeTempoBpm(projectTempoBpm)
    const source = normalizeTempoBpm(sourceTempoBpm)

    if (!project || !source) {
        return 1
    }

    return project / source
}

export function shouldFitTempo(tempoRatio: number) {
    return (
        Number.isFinite(tempoRatio) &&
        tempoRatio > 0 &&
        Math.abs(tempoRatio - 1) > MIN_TEMPO_FIT_RATIO_DELTA
    )
}

export function getFramesPerBeat(sampleRate: number, tempoBpm: number) {
    return (sampleRate * 60) / tempoBpm
}

/**
 * Length the stretched loop must have so it lines up with the project grid.
 *
 * When the source is a whole number of beats (the normal case for a loop), the
 * result is an exact whole number of beats at the project tempo, which is what
 * makes the fitted file drop onto REAPER's grid without drift. Sources that are
 * not beat-aligned fall back to plain ratio scaling.
 */
export function resolveFittedFrameCount({
    projectTempoBpm,
    sampleRate,
    sourceFrames,
    sourceTempoBpm,
}: {
    projectTempoBpm: number | null | undefined
    sampleRate: number
    sourceFrames: number
    sourceTempoBpm: number | null | undefined
}): number | null {
    const project = normalizeTempoBpm(projectTempoBpm)
    const source = normalizeTempoBpm(sourceTempoBpm)

    if (
        !project ||
        !source ||
        !Number.isFinite(sampleRate) ||
        sampleRate <= 0 ||
        !Number.isFinite(sourceFrames) ||
        sourceFrames <= 0
    ) {
        return null
    }

    const sourceBeats = sourceFrames / getFramesPerBeat(sampleRate, source)
    const roundedBeats = Math.round(sourceBeats)

    if (
        roundedBeats > 0 &&
        Math.abs(sourceBeats - roundedBeats) <= BEAT_SNAP_TOLERANCE_BEATS
    ) {
        return Math.max(
            1,
            Math.round(roundedBeats * getFramesPerBeat(sampleRate, project)),
        )
    }

    return Math.max(1, Math.round((sourceFrames * source) / project))
}

export function isAutoDetectedKeyReliable(context: {
    confidence?: number | null
    key?: string | null
    noteCount?: number | null
} | null | undefined) {
    if (!normalizeKeyName(context?.key)) {
        return false
    }

    return (
        (context?.confidence ?? 0) >= MIN_AUTO_KEY_CONFIDENCE &&
        (context?.noteCount ?? 0) >= MIN_AUTO_KEY_NOTE_COUNT
    )
}

export function buildLoopFitSuffix({
    fitKey,
    fitTempo,
    targetChordType,
    targetKey,
    tempoBpm,
}: {
    fitKey: boolean
    fitTempo: boolean
    targetChordType: string | null
    targetKey: string | null
    tempoBpm: number | null
}) {
    const parts = ["splicerr-fit"]

    if (fitTempo && tempoBpm && Number.isFinite(tempoBpm)) {
        parts.push(`${Math.round(tempoBpm * 100) / 100}bpm`.replace(".", "-"))
    }

    if (fitKey && targetKey) {
        parts.push(targetKey.replace("#", "s"))

        if (targetChordType) {
            parts.push(targetChordType)
        }
    }

    if (parts.length === 1) {
        return ""
    }

    return `__${parts.join("_")}`
}
