import { fetch } from "@tauri-apps/plugin-http"

import { querySplice, SamplesSearch } from "$lib/splice/api"
import { descrambleSample } from "$lib/splice/descrambler"
import type {
    AssetCategorySlug,
    AssetSortType,
    ChordType,
    Key,
    SampleAsset,
    SamplesSearchResponse,
    SortOrder,
    TagSummaryEntry,
} from "$lib/splice/types"
import { createPlayablePreviewBlobURL } from "./preview-audio"

import { globalAudio } from "./audio.svelte"
import { loading } from "./loading.svelte"
import {
    appendUniqueItemsByUuid,
    dedupeItemsByUuid,
    filterItemsByExcludedTags,
    resolveAssetFetchPlan,
} from "./release-logic"
import { raceWithAbort, throwIfAborted } from "./cancellation"

export const DEFAULT_SORT = "relevance"
export const PER_PAGE = 50

export interface AssetQuerySnapshot {
    asset_category_slug: AssetCategorySlug | null
    bpm: string | null
    chord_type: ChordType | null
    excluded_tags: string[]
    key: Key | null
    max_bpm: number | null
    min_bpm: number | null
    order: SortOrder
    query: string
    random_seed: string
    sort: AssetSortType
    tag_labels: Record<string, string>
    tags: string[]
}

export interface CollectSampleAssetsProgress {
    collected: number
    page: number
    requested: number
    totalPages: number
    totalRecords: number
}

export interface AssetTagOption {
    count?: number
    id: string
    label: string
}

export const randomSeed = () =>
    Math.floor(Math.random() * Number.MAX_SAFE_INTEGER).toString()

export const dataStore = $state({
    sampleAssets: [] as SampleAsset[],
    descrambledSamples: new Map<string, string>(),
    tags: [] as string[],
    excluded_tags: [] as string[],
    tag_summary: [] as TagSummaryEntry[],
    total_records: 0,
})

export const keys = [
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

export const chord_types = ["major", "minor"]

export const queryStore = $state({
    query: "",
    sort: DEFAULT_SORT as AssetSortType,
    random_seed: randomSeed(),
    order: "DESC" as SortOrder,
    page: 1,
    asset_category_slug: null as AssetCategorySlug | null,
    bpm: null as string | null,
    min_bpm: null as number | null,
    max_bpm: null as number | null,
    key: null as Key | null,
    chord_type: null as ChordType | null,
})

const queryIdentity = $derived({
    query: queryStore.query,
    sort: queryStore.sort,
    order: queryStore.order,
    random_seed: queryStore.random_seed,
    tags: dataStore.tags,
    excluded_tags: dataStore.excluded_tags,
    asset_category_slug: queryStore.asset_category_slug,
    bpm: queryStore.bpm?.toString(),
    min_bpm: queryStore.min_bpm,
    max_bpm: queryStore.max_bpm,
    key: queryStore.key,
    chord_type: queryStore.chord_type,
})

function findKnownTagLabel(tagId: string) {
    const summaryTag = dataStore.tag_summary.find(
        (entry) => entry.tag.uuid === tagId,
    )?.tag
    if (summaryTag) {
        return summaryTag.label
    }

    for (const sampleAsset of dataStore.sampleAssets) {
        const sampleTag = sampleAsset.tags.find((tag) => tag.uuid === tagId)
        if (sampleTag) {
            return sampleTag.label
        }
    }

    return tagId
}

function createTagLabelSnapshot(tagIds: string[]) {
    return Object.fromEntries(
        [...new Set(tagIds)].map((tagId) => [
            tagId,
            findKnownTagLabel(tagId),
        ]),
    )
}

export function createAssetQuerySnapshot(): AssetQuerySnapshot {
    const activeTagIds = [...dataStore.tags, ...dataStore.excluded_tags]

    return {
        asset_category_slug: queryStore.asset_category_slug,
        bpm: queryStore.bpm?.toString() ?? null,
        chord_type: queryStore.chord_type,
        excluded_tags: [...dataStore.excluded_tags],
        key: queryStore.key,
        max_bpm: queryStore.max_bpm,
        min_bpm: queryStore.min_bpm,
        order: queryStore.order,
        query: queryStore.query,
        random_seed: queryStore.random_seed,
        sort: queryStore.sort,
        tag_labels: createTagLabelSnapshot(activeTagIds),
        tags: [...dataStore.tags],
    }
}

export const storeCallbacks = $state({
    onbeforedataupdate: null as (() => void) | null,
    onbeforetagsupdate: null as (() => void) | null,
})

let currentQueryIdentity = ""
const inFlightDescrambles = new Map<string, Promise<string>>()
const inFlightPlayablePreviews = new Map<string, Promise<string>>()

function createSamplesSearchVariables<
    T extends { excluded_tags?: string[]; tag_labels?: Record<string, string> },
>(query: T) {
    const variables = { ...query }
    delete variables.excluded_tags
    delete variables.tag_labels
    return variables
}

export async function fetchAssetSearchPage(
    query: AssetQuerySnapshot,
    page: number,
    limit: number = PER_PAGE,
    options: { signal?: AbortSignal } = {},
) {
    throwIfAborted(options.signal)
    const response = await querySplice(SamplesSearch, {
        ...createSamplesSearchVariables(query),
        limit,
        page,
    }, {
        signal: options.signal,
    })
    throwIfAborted(options.signal)
    const searchResult = (response as SamplesSearchResponse)?.data?.assetsSearch

    if (!searchResult) {
        throw new Error("Splice did not return an assetsSearch payload")
    }

    const sourceItems = dedupeItemsByUuid(searchResult.items)

    return {
        currentPage: searchResult.pagination_metadata.currentPage,
        items: filterItemsByExcludedTags(sourceItems, query.excluded_tags),
        sourceItemCount: sourceItems.length,
        totalPages: searchResult.pagination_metadata.totalPages,
        totalRecords: searchResult.response_metadata.records,
    }
}

export async function fetchTagOptionsForQuery(
    query: AssetQuerySnapshot,
    options: { signal?: AbortSignal } = {},
): Promise<AssetTagOption[]> {
    throwIfAborted(options.signal)
    const lookupQuery: AssetQuerySnapshot = {
        ...query,
        excluded_tags: [],
        tag_labels: {},
        tags: [],
    }
    const response = await querySplice(SamplesSearch, {
        ...createSamplesSearchVariables(lookupQuery),
        limit: PER_PAGE,
        page: 1,
    }, {
        signal: options.signal,
    })
    throwIfAborted(options.signal)
    const searchResult = (response as SamplesSearchResponse)?.data?.assetsSearch

    if (!searchResult) {
        throw new Error("Splice did not return an assetsSearch payload")
    }

    const tagOptions = new Map<string, AssetTagOption>()
    searchResult.tag_summary.forEach((entry) => {
        tagOptions.set(entry.tag.uuid, {
            count: entry.count,
            id: entry.tag.uuid,
            label: entry.tag.label,
        })
    })
    searchResult.items.forEach((sampleAsset) => {
        sampleAsset.tags.forEach((tag) => {
            if (!tagOptions.has(tag.uuid)) {
                tagOptions.set(tag.uuid, {
                    id: tag.uuid,
                    label: tag.label,
                })
            }
        })
    })

    return [...tagOptions.values()].sort((left, right) =>
        left.label.localeCompare(right.label),
    )
}

export async function collectSampleAssetsForQuery(
    query: AssetQuerySnapshot,
    requestedCount: number,
    options: {
        onProgress?: (progress: CollectSampleAssetsProgress) => void
        signal?: AbortSignal
    } = {},
) {
    const targetCount = Math.max(1, Math.floor(requestedCount))
    const collectedItems: SampleAsset[] = []
    const seenItemIds = new Set<string>()
    let currentPage = 1
    let totalPages = 1
    let totalRecords = 0

    while (currentPage <= totalPages && collectedItems.length < targetCount) {
        throwIfAborted(options.signal)
        const pageResult = await fetchAssetSearchPage(query, currentPage, PER_PAGE, {
            signal: options.signal,
        })
        throwIfAborted(options.signal)

        totalPages = pageResult.totalPages
        totalRecords = pageResult.totalRecords

        for (const item of pageResult.items) {
            if (seenItemIds.has(item.uuid)) {
                continue
            }

            seenItemIds.add(item.uuid)
            collectedItems.push(item)

            if (collectedItems.length >= targetCount) {
                break
            }
        }

        if (pageResult.sourceItemCount === 0) {
            break
        }

        options.onProgress?.({
            collected: collectedItems.length,
            page: currentPage,
            requested: targetCount,
            totalPages,
            totalRecords,
        })

        currentPage += 1
    }

    return {
        items: collectedItems,
        totalRecords,
    }
}

export const fetchAssets = () => {
    const identityBeforeFetch = JSON.stringify(queryIdentity)
    const { isNewQuery, requestedPage, storedPage } = resolveAssetFetchPlan(
        currentQueryIdentity,
        identityBeforeFetch,
        queryStore.page
    )

    if (isNewQuery) {
        queryStore.page = storedPage
        storeCallbacks.onbeforedataupdate?.()
    }

    loading.assets = true

    querySplice(SamplesSearch, {
        ...createSamplesSearchVariables(queryIdentity),
        page: requestedPage,
        limit: PER_PAGE,
    })
        .then((response) => {
            const searchResult = (response as SamplesSearchResponse)?.data
                ?.assetsSearch

            if (!searchResult) {
                throw new Error("Splice did not return an assetsSearch payload")
            }

            const nextSampleAssets = filterItemsByExcludedTags(
                dedupeItemsByUuid(searchResult.items),
                queryIdentity.excluded_tags,
            )
            const identityAfterFetch = JSON.stringify(queryIdentity)

            if (identityBeforeFetch != identityAfterFetch) {
                console.info("Ignored stale assets")
                return
            }

            if (!isNewQuery && identityBeforeFetch == currentQueryIdentity) {
                const appendedSampleAssets = appendUniqueItemsByUuid(
                    dataStore.sampleAssets,
                    nextSampleAssets
                )

                dataStore.sampleAssets.push(...appendedSampleAssets)
                console.info("Loaded more assets")
            } else {
                for (const sampleAsset of dataStore.sampleAssets) {
                    if (
                        !nextSampleAssets.some(
                            (other) => sampleAsset.uuid == other.uuid,
                        ) &&
                        sampleAsset.uuid != globalAudio.currentAsset?.uuid
                    ) {
                        freeDescrambledSample(sampleAsset.uuid)
                    }
                }

                dataStore.sampleAssets = nextSampleAssets
                currentQueryIdentity = identityAfterFetch
                console.info("Loaded new assets")
            }

            dataStore.total_records = searchResult.response_metadata.records
            storeCallbacks.onbeforetagsupdate?.()
            dataStore.tag_summary = searchResult.tag_summary
            loading.assets = false
            loading.beforeFirstLoad = false
            loading.fetchError = null
        })
        .catch((error: Error) => {
            console.error("Failed to fetch assets", error)
            loading.fetchError = error
            loading.assets = false
        })
}

export async function getDescrambledSampleURL(sampleAsset: SampleAsset) {
    return await getDescrambledSampleURLWithOptions(sampleAsset)
}

export async function getDescrambledSampleURLWithOptions(
    sampleAsset: SampleAsset,
    options: { signal?: AbortSignal } = {},
) {
    throwIfAborted(options.signal)
    const existingBlobURL = dataStore.descrambledSamples.get(sampleAsset.uuid)
    if (existingBlobURL) {
        console.info("Reusing descrambled sample blob")
        return existingBlobURL
    }

    const existingDescramble = inFlightDescrambles.get(sampleAsset.uuid)
    if (existingDescramble) {
        console.info("Reusing in-flight descramble")
        return await raceWithAbort(existingDescramble, options.signal)
    }

    const nextDescramble = (async () => {
        loading.samples.add(sampleAsset.uuid)
        loading.samplesCount++

        try {
            const previewUrl = sampleAsset.files[0]?.url
            if (!previewUrl) {
                throw new Error("Sample preview URL is missing")
            }

            throwIfAborted(options.signal)
            const response = await fetch(previewUrl, {
                signal: options.signal,
            })
            throwIfAborted(options.signal)
            if (!response.ok) {
                throw new Error(
                    `Sample preview request failed with status ${response.status}`,
                )
            }

            const data = new Uint8Array(await response.arrayBuffer())
            throwIfAborted(options.signal)
            const descrambledData = descrambleSample(data)
            throwIfAborted(options.signal)
            const blob = new Blob([descrambledData], {
                type: "audio/mp3",
            })
            const blobURL = window.URL.createObjectURL(blob)

            if (options.signal?.aborted) {
                window.URL.revokeObjectURL(blobURL)
                throwIfAborted(options.signal)
            }

            dataStore.descrambledSamples.set(sampleAsset.uuid, blobURL)

            console.info("Created descrambled sample blob")
            return blobURL
        } finally {
            loading.samples.delete(sampleAsset.uuid)
            loading.samplesCount--
            inFlightDescrambles.delete(sampleAsset.uuid)
        }
    })()

    inFlightDescrambles.set(sampleAsset.uuid, nextDescramble)
    return await raceWithAbort(nextDescramble, options.signal)
}

export async function getPlayableSampleURL(sampleAsset: SampleAsset) {
    const playableBlobKey = `${sampleAsset.uuid}:playable`
    const existingBlobURL =
        dataStore.descrambledSamples.get(playableBlobKey)
    if (existingBlobURL) {
        console.info("Reusing playable sample blob")
        return existingBlobURL
    }

    const existingPreviewRender = inFlightPlayablePreviews.get(sampleAsset.uuid)
    if (existingPreviewRender) {
        console.info("Reusing in-flight playable sample render")
        return await existingPreviewRender
    }

    const nextPreviewRender = (async () => {
        const descrambledSampleUrl = await getDescrambledSampleURL(sampleAsset)
        const playableBlobURL = await createPlayablePreviewBlobURL(
            descrambledSampleUrl,
            sampleAsset,
        )

        dataStore.descrambledSamples.set(playableBlobKey, playableBlobURL)

        console.info("Created playable sample blob")
        return playableBlobURL
    })().finally(() => {
        inFlightPlayablePreviews.delete(sampleAsset.uuid)
    })

    inFlightPlayablePreviews.set(sampleAsset.uuid, nextPreviewRender)
    return await nextPreviewRender
}

export function freeDescrambledSample(uuid: string) {
    const existingBlobURL = dataStore.descrambledSamples.get(uuid)
    const existingPlayableBlobURL =
        dataStore.descrambledSamples.get(`${uuid}:playable`)

    if (!existingBlobURL && !existingPlayableBlobURL) {
        return false
    }

    if (existingBlobURL) {
        dataStore.descrambledSamples.delete(uuid)
        window.URL.revokeObjectURL(existingBlobURL)
    }

    if (existingPlayableBlobURL) {
        dataStore.descrambledSamples.delete(`${uuid}:playable`)
        window.URL.revokeObjectURL(existingPlayableBlobURL)
    }

    console.info("Freed sample preview blobs")

    return true
}
