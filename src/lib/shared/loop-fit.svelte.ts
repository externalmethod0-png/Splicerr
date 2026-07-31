import type { SampleAsset, ChordType, Key } from "$lib/splice/types"

import { config } from "$lib/shared/config.svelte"
import {
    buildLoopFitSuffix,
    getPitchShiftSemitones,
    isAutoDetectedKeyReliable,
    normalizeChordType,
    normalizeKeyName,
    normalizeTempoBpm,
    resolveFittedFrameCount,
    resolveTempoRatio,
    shouldFitTempo,
} from "$lib/shared/loop-fit-math"
import { renderLoopFitAudio } from "$lib/shared/loop-fit-render"
import { getLoopFitContext } from "../../shims/native-bridge"

export interface LoopFitSelection {
    chordType: ChordType | null
    key: Key
}

export interface LoopFitRenderPlan {
    fitKey: boolean
    fitTempo: boolean
    mode: "basic" | "fit_loops"
    notice: string | null
    pitchSemitones: number
    sourceTempoBpm: number | null
    suffix: string
    targetChordType: ChordType | null
    targetKey: Key | null
    targetTempoBpm: number | null
    tempoRatio: number
}

type LoopFitContext = Awaited<ReturnType<typeof getLoopFitContext>>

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

/** Last reason a loop was saved without fitting, surfaced in the browser footer. */
export const loopFitStatus = $state({ notice: "" })

// Remembers what the user answered per project, including an explicit skip, so
// the prompt never reappears for every single loop in a session.
const keyDecisionCache = new Map<string, LoopFitSelection | null>()

function buildProjectKeyCacheKey(projectPath: string | null | undefined) {
    return projectPath?.trim().toLowerCase() || "__active_project__"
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

function resolveKeyPrompt(selection: LoopFitSelection | null) {
    const resolver = loopFitKeyDialog.resolve
    loopFitKeyDialog.open = false
    loopFitKeyDialog.resolve = null
    loopFitKeyDialog.error = ""

    keyDecisionCache.set(
        buildProjectKeyCacheKey(loopFitKeyDialog.projectPath),
        selection,
    )

    resolver?.(selection)
}

/** Closing or cancelling the dialog keeps the download going with tempo-only fitting. */
export function cancelLoopFitKeyPrompt() {
    resolveKeyPrompt(null)
}

export function skipLoopFitKeyPrompt() {
    resolveKeyPrompt(null)
}

export function confirmLoopFitKeyPrompt() {
    if (!loopFitKeyDialog.selectedKey) {
        loopFitKeyDialog.error =
            "Choose a target key, or use Skip to match tempo only."
        return
    }

    resolveKeyPrompt({
        chordType: loopFitKeyDialog.selectedChordType,
        key: loopFitKeyDialog.selectedKey,
    })
}

export function clearLoopFitKeyDecisions() {
    keyDecisionCache.clear()
}

async function requestLoopFitKeySelection(
    context: LoopFitContext,
): Promise<LoopFitSelection | null> {
    const cacheKey = buildProjectKeyCacheKey(context?.projectPath)
    if (keyDecisionCache.has(cacheKey)) {
        return keyDecisionCache.get(cacheKey) ?? null
    }

    return await new Promise<LoopFitSelection | null>((resolve) => {
        loopFitKeyDialog.projectPath = context?.projectPath ?? null
        loopFitKeyDialog.pendingProjectKey = formatProjectKeyLabel(
            normalizeKeyName(context?.key) as Key | null,
            normalizeChordType(context?.chordType),
            context?.confidence ?? 0,
        )
        loopFitKeyDialog.confidence = context?.confidence ?? 0
        loopFitKeyDialog.source = context?.source ?? "none"
        loopFitKeyDialog.suggestedKey = normalizeKeyName(
            context?.key,
        ) as Key | null
        loopFitKeyDialog.suggestedChordType = normalizeChordType(
            context?.chordType,
        )
        loopFitKeyDialog.selectedKey = normalizeKeyName(
            context?.key,
        ) as Key | null
        loopFitKeyDialog.selectedChordType = normalizeChordType(
            context?.chordType,
        )
        loopFitKeyDialog.error = ""
        loopFitKeyDialog.resolve = resolve
        loopFitKeyDialog.open = true
    })
}

async function resolveTargetKey(
    context: LoopFitContext,
): Promise<LoopFitSelection | null> {
    const keyMode = config.loop_fit_key_mode

    if (keyMode === "off") {
        return null
    }

    if (keyMode === "fixed") {
        const fixedKey = normalizeKeyName(config.loop_fit_key) as Key | null
        if (fixedKey) {
            return {
                chordType: normalizeChordType(config.loop_fit_chord_type),
                key: fixedKey,
            }
        }
    }

    if (isAutoDetectedKeyReliable(context)) {
        return {
            chordType: normalizeChordType(context?.chordType),
            key: normalizeKeyName(context?.key) as Key,
        }
    }

    if (keyMode === "ask") {
        return await requestLoopFitKeySelection(context)
    }

    // "auto" (and "fixed" without a configured key): never block the download,
    // just leave the pitch untouched and match the tempo.
    return null
}

function buildBasicPlan(notice: string | null = null): LoopFitRenderPlan {
    loopFitStatus.notice = notice ?? ""

    return {
        fitKey: false,
        fitTempo: false,
        mode: "basic",
        notice,
        pitchSemitones: 0,
        sourceTempoBpm: null,
        suffix: "",
        targetChordType: null,
        targetKey: null,
        targetTempoBpm: null,
        tempoRatio: 1,
    }
}

export async function buildLoopFitRenderPlan(
    sampleAsset: SampleAsset,
): Promise<LoopFitRenderPlan> {
    if (config.download_mode !== "fit_loops") {
        return buildBasicPlan()
    }

    if (sampleAsset.asset_category_slug !== "loop") {
        return buildBasicPlan()
    }

    const sourceKey = normalizeKeyName(sampleAsset.key) as Key | null
    const sourceTempoBpm = normalizeTempoBpm(sampleAsset.bpm)

    if (!sourceKey && !sourceTempoBpm) {
        return buildBasicPlan(
            "This loop has no BPM or key metadata, so it was saved unchanged.",
        )
    }

    const context = await getLoopFitContext()
    const projectTempoBpm = normalizeTempoBpm(context?.tempoBpm)

    if (!projectTempoBpm && !sourceKey) {
        return buildBasicPlan(
            "Splicerr could not read the current project tempo, so the loop was saved unchanged.",
        )
    }

    const tempoRatio = resolveTempoRatio(projectTempoBpm, sourceTempoBpm)
    const fitTempo = Boolean(sourceTempoBpm) && shouldFitTempo(tempoRatio)

    const targetSelection = sourceKey ? await resolveTargetKey(context) : null
    const targetKey = targetSelection?.key ?? null
    const targetChordType = targetSelection?.chordType ?? null
    const pitchSemitones =
        sourceKey && targetKey
            ? getPitchShiftSemitones(sourceKey, targetKey)
            : 0
    const fitKey = pitchSemitones !== 0

    if (!fitTempo && !fitKey) {
        const notice =
            !projectTempoBpm && sourceTempoBpm
                ? "Splicerr could not read the current project tempo, so the loop was saved unchanged."
                : null
        return buildBasicPlan(notice)
    }

    loopFitStatus.notice = ""

    return {
        fitKey,
        fitTempo,
        mode: "fit_loops",
        notice: null,
        pitchSemitones,
        sourceTempoBpm,
        suffix: buildLoopFitSuffix({
            fitKey,
            fitTempo,
            targetChordType,
            targetKey,
            tempoBpm: projectTempoBpm,
        }),
        targetChordType,
        targetKey,
        targetTempoBpm: projectTempoBpm,
        tempoRatio,
    }
}

export function renderPlannedLoopFitAudio(
    decoded: { channels: Float32Array[]; sampleRate: number },
    plan: LoopFitRenderPlan,
) {
    if (plan.mode !== "fit_loops") {
        return decoded.channels
    }

    const targetFrameCount = plan.fitTempo
        ? resolveFittedFrameCount({
              projectTempoBpm: plan.targetTempoBpm,
              sampleRate: decoded.sampleRate,
              sourceFrames: decoded.channels[0]?.length ?? 0,
              sourceTempoBpm: plan.sourceTempoBpm,
          })
        : null

    return renderLoopFitAudio(decoded.channels, {
        pitchSemitones: plan.pitchSemitones,
        targetFrameCount,
        tempoRatio: plan.fitTempo ? plan.tempoRatio : 1,
    })
}

export { renderLoopFitAudio }
