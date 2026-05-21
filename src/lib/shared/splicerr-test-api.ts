import type { SampleAsset } from "$lib/splice/types"

import { globalAudio } from "./audio.svelte"
import { config, loadConfig, validateSamplesDir } from "./config.svelte"
import { saveSample } from "./files.svelte"
import { loading } from "./loading.svelte"
import {
    DEFAULT_SORT,
    dataStore,
    fetchAssets,
    queryStore,
} from "./store.svelte"
import { insertMediaFile } from "../../shims/native-bridge"

export interface SplicerrSmokeOptions {
    query?: string
    timeoutMs?: number
}

export interface SplicerrSmokeResult {
    previewError: string | null
    previewOk: boolean
    projectSamplesDir: string | null
    query: string
    resultCount: number
    sampleName: string
    sampleUuid: string
    savedPath: string
    totalRecords: number
}

const BROWSER_PAGE_SELECTOR = '[data-splicerr-page="browser"]'

function sleep(ms: number) {
    return new Promise<void>((resolve) => window.setTimeout(resolve, ms))
}

function hasBrowserPage() {
    return !!document.querySelector(BROWSER_PAGE_SELECTOR)
}

function describeError(error: unknown) {
    if (error instanceof Error) {
        return error.stack ?? error.message
    }

    if (typeof error === "string") {
        return error
    }

    return JSON.stringify(error)
}

function setSmokeStep(step: string, detail?: Record<string, unknown>) {
    const runtimeState =
        (window as Window & {
            __splicerrRuntimeTestState?: Record<string, unknown>
        }).__splicerrRuntimeTestState

    if (!runtimeState || typeof runtimeState != "object") {
        return
    }

    runtimeState.step = step
    if (detail) {
        Object.assign(runtimeState, detail)
    }
}

async function waitFor<T>(
    label: string,
    readValue: () => T | null | undefined,
    timeoutMs: number,
) {
    const deadline = Date.now() + timeoutMs

    while (Date.now() < deadline) {
        const value = readValue()
        if (value != null) {
            return value
        }

        await sleep(50)
    }

    throw new Error(`Timed out waiting for ${label}`)
}

async function withTimeout<T>(
    label: string,
    promise: Promise<T>,
    timeoutMs: number,
) {
    return await Promise.race([
        promise,
        sleep(timeoutMs).then(() => {
            throw new Error(`Timed out during ${label}`)
        }),
    ])
}

async function waitForIdleAssets(timeoutMs: number) {
    const deadline = Date.now() + timeoutMs

    while (Date.now() < deadline) {
        if (!loading.assets) {
            if (loading.fetchError) {
                throw loading.fetchError
            }

            return
        }

        await sleep(50)
    }

    throw new Error("Timed out waiting for Splice search results")
}

function resetSearchState(query: string) {
    dataStore.tags = []
    dataStore.excluded_tags = []
    queryStore.asset_category_slug = null
    queryStore.bpm = null
    queryStore.chord_type = null
    queryStore.key = null
    queryStore.max_bpm = null
    queryStore.min_bpm = null
    queryStore.order = "DESC"
    queryStore.page = 1
    queryStore.query = query
    queryStore.sort = DEFAULT_SORT
}

async function waitForFirstSample(timeoutMs: number) {
    return await waitFor<SampleAsset>(
        "first sample result",
        () => dataStore.sampleAssets[0],
        timeoutMs,
    )
}

async function previewSample(sampleAsset: SampleAsset, timeoutMs: number) {
    await withTimeout(
        "preview playback",
        globalAudio.playSampleAsset(sampleAsset),
        Math.min(timeoutMs, 15_000),
    )
    await waitFor(
        "preview start",
        () => (!globalAudio.paused ? true : null),
        Math.min(timeoutMs, 5_000),
    )

    return sampleAsset.uuid
}

async function runSmoke(options: SplicerrSmokeOptions = {}) {
    if (!hasBrowserPage()) {
        throw new Error("Splicerr browser page is not mounted")
    }

    const timeoutMs = Math.max(2_000, options.timeoutMs ?? 45_000)
    const query = (options.query ?? "kick").trim() || "kick"

    setSmokeStep("load-config")
    await loadConfig()
    setSmokeStep("validate-samples-dir")
    const samplesDirValid = await validateSamplesDir()
    if (!samplesDirValid) {
        throw new Error("Samples directory is invalid")
    }

    setSmokeStep("fetch-assets")
    resetSearchState(query)
    fetchAssets()
    await waitForIdleAssets(timeoutMs)

    setSmokeStep("select-first-sample", {
        resultCount: dataStore.sampleAssets.length,
        totalRecords: dataStore.total_records,
    })
    const sampleAsset = await waitForFirstSample(timeoutMs)
    let previewOk = false
    let previewError: string | null = null

    try {
        setSmokeStep("preview-sample", {
            sampleName: sampleAsset.name,
            sampleUuid: sampleAsset.uuid,
        })
        await previewSample(sampleAsset, timeoutMs)
        previewOk = true
    } catch (error) {
        previewError = describeError(error)
    }

    setSmokeStep("save-sample", {
        previewError,
        previewOk,
    })
    const savedPath = await withTimeout(
        "save sample",
        saveSample(sampleAsset),
        Math.min(timeoutMs, 30_000),
    )

    setSmokeStep("insert-sample", {
        previewError,
        previewOk,
        savedPath,
    })
    const inserted = await withTimeout(
        "insert sample",
        insertMediaFile(savedPath),
        Math.min(timeoutMs, 15_000),
    )
    if (!inserted) {
        throw new Error("Failed to insert saved media into the current project")
    }

    setSmokeStep("pause-preview", {
        inserted,
        previewError,
        previewOk,
        savedPath,
    })
    await globalAudio.pause()

    setSmokeStep("complete", {
        inserted,
        previewError,
        previewOk,
        savedPath,
    })
    return {
        previewError,
        previewOk,
        projectSamplesDir: config.samples_dir,
        query,
        resultCount: dataStore.sampleAssets.length,
        sampleName: sampleAsset.name,
        sampleUuid: sampleAsset.uuid,
        savedPath,
        totalRecords: dataStore.total_records,
    } satisfies SplicerrSmokeResult
}

const testApi = {
    async getState() {
        return {
            assetsLoading: loading.assets,
            currentSampleUuid: globalAudio.currentAsset?.uuid ?? null,
            fetchError: loading.fetchError?.message ?? null,
            hasBrowserPage: hasBrowserPage(),
            pathname: window.location.pathname,
            resultCount: dataStore.sampleAssets.length,
            samplesDir: config.samples_dir,
        }
    },
    runSmoke,
}

export function installSplicerrTestApi() {
    window.SplicerrTestApi = testApi
    return testApi
}
