import type {
    AssetCategorySlug,
    AssetFile,
    AssetPrice,
    AssetTag,
    AssetSortType,
    ChordType,
    Key,
    PackAsset,
    SampleAsset,
    SortOrder,
} from "../splice/types"
import type {
    SplicerrInsertTarget,
    SplicerrPresetTrackRequest,
} from "../../types/reaper-bridge"
import type { AssetQuerySnapshot } from "./store.svelte"

export const IMPORT_QUEUE_DOCUMENT_VERSION = 1
export const IMPORT_QUEUE_PRESET_KIND = "splicerr-import-queue-preset"
export const IMPORT_QUEUE_PRESET_VERSION = 2
export const MIN_SUPPORTED_IMPORT_QUEUE_PRESET_VERSION = 1

export type ImportQueueEntryStatus =
    | "cancelled"
    | "done"
    | "failed"
    | "queued"
    | "running"

export interface PersistentImportQueueEntry {
    count: number
    error: string
    failedSamples: PersistentImportQueueFailedSample[]
    id: string
    insertTarget: SplicerrInsertTarget
    insertedCount: number
    querySnapshot: AssetQuerySnapshot
    resolvedCount: number | null
    status: ImportQueueEntryStatus
    statusDetail: string
    summary: string
    title: string
}

export interface PersistentImportQueueFailedSample {
    error: string
    phase: "insert" | "save"
    sampleAsset: SampleAsset
}

export interface PersistentImportQueueDocument {
    entries: PersistentImportQueueEntry[]
    version: typeof IMPORT_QUEUE_DOCUMENT_VERSION
}

export interface ImportQueuePresetDocument {
    compatibility: ImportQueuePresetCompatibility
    createdAt: string
    entries: PersistentImportQueueEntry[]
    kind: typeof IMPORT_QUEUE_PRESET_KIND
    name: string
    version: typeof IMPORT_QUEUE_PRESET_VERSION
}

export interface ImportQueuePresetCompatibility {
    minReaderVersion: typeof MIN_SUPPORTED_IMPORT_QUEUE_PRESET_VERSION
    writerVersion: typeof IMPORT_QUEUE_PRESET_VERSION
}

export interface QueuePresetTrackRequest extends SplicerrPresetTrackRequest {
    sourceTrackKey: string
}

export interface ImportQueueEditDraft {
    asset_category_slug: AssetCategorySlug | ""
    bpm: string
    chord_type: ChordType | ""
    count: string
    excluded_tags: string[]
    id: string
    insertTarget: SplicerrInsertTarget
    key: Key | ""
    max_bpm: string
    min_bpm: string
    order: SortOrder
    query: string
    random_seed: string
    sort: AssetSortType
    tagLabels: Record<string, string>
    tags: string[]
    title: string
}

const VALID_SORTS = new Set<AssetSortType>([
    "bpm",
    "duration",
    "key",
    "name",
    "popularity",
    "random",
    "recency",
    "relevance",
])
const VALID_ORDERS = new Set<SortOrder>(["ASC", "DESC"])
const VALID_CATEGORIES = new Set<AssetCategorySlug>(["loop", "oneshot"])

const DEFAULT_SORT: AssetSortType = "relevance"
const DEFAULT_ORDER: SortOrder = "DESC"
const INTERRUPTED_QUEUE_DETAIL =
    "Interrupted when the window closed. Retry to continue."

function isRecord(value: unknown): value is Record<string, unknown> {
    return typeof value === "object" && value !== null && !Array.isArray(value)
}

function asString(value: unknown, fallback = "") {
    return typeof value === "string" ? value : fallback
}

function asNullableString(value: unknown) {
    return typeof value === "string" && value.length > 0 ? value : null
}

function asFiniteNumber(value: unknown, fallback: number) {
    return typeof value === "number" && Number.isFinite(value)
        ? value
        : fallback
}

function asFiniteVersion(value: unknown, fallback: number) {
    const version = asFiniteNumber(value, fallback)
    return Math.max(1, Math.floor(version))
}

function asNullableFiniteNumber(value: unknown) {
    return typeof value === "number" && Number.isFinite(value) ? value : null
}

function asStringArray(value: unknown) {
    if (!Array.isArray(value)) {
        return []
    }

    return value.filter((item): item is string => typeof item === "string")
}

function asStringRecord(value: unknown) {
    if (!isRecord(value)) {
        return {}
    }

    return Object.fromEntries(
        Object.entries(value).filter(
            (entry): entry is [string, string] =>
                typeof entry[1] === "string" && entry[1].trim().length > 0,
        ),
    )
}

function uniqueStringList(values: string[]) {
    return [...new Set(values.map((value) => value.trim()).filter(Boolean))]
}

function normalizeAssetPrice(value: unknown): AssetPrice | null {
    if (!isRecord(value)) {
        return null
    }

    const currency = asString(value.currency)
    if (!currency) {
        return null
    }

    return {
        __typename: asString(value.__typename, "AssetPrice"),
        amount: asFiniteNumber(value.amount, 0),
        currency,
    }
}

function normalizeAssetPrices(value: unknown): AssetPrice[] {
    if (!Array.isArray(value)) {
        return []
    }

    return value
        .map(normalizeAssetPrice)
        .filter((entry): entry is AssetPrice => Boolean(entry))
}

function normalizeAssetTag(value: unknown): AssetTag | null {
    if (!isRecord(value)) {
        return null
    }

    const uuid = asString(value.uuid)
    const label = asString(value.label)
    if (!uuid || !label) {
        return null
    }

    return {
        __typename: asString(value.__typename, "AssetTag"),
        label,
        uuid,
    }
}

function normalizeAssetTags(value: unknown): AssetTag[] {
    if (!Array.isArray(value)) {
        return []
    }

    return value
        .map(normalizeAssetTag)
        .filter((entry): entry is AssetTag => Boolean(entry))
}

function normalizeAssetFile(value: unknown): AssetFile | null {
    if (!isRecord(value)) {
        return null
    }

    const url = asString(value.url)
    if (!url) {
        return null
    }

    return {
        __typename: asString(value.__typename, "AssetFile"),
        asset_file_type_slug: asString(value.asset_file_type_slug),
        hash: asNullableString(value.hash) ?? undefined,
        name: asNullableString(value.name) ?? undefined,
        path: asString(value.path),
        url,
        uuid: asString(value.uuid),
    }
}

function normalizeAssetFiles(value: unknown): AssetFile[] {
    if (!Array.isArray(value)) {
        return []
    }

    return value
        .map(normalizeAssetFile)
        .filter((entry): entry is AssetFile => Boolean(entry))
}

function normalizePackAsset(value: unknown): PackAsset | null {
    if (!isRecord(value)) {
        return null
    }

    const uuid = asString(value.uuid)
    const name = asString(value.name)
    if (!uuid || !name) {
        return null
    }

    return {
        __typename: asString(value.__typename, "PackAsset"),
        files: normalizeAssetFiles(value.files),
        name,
        permalink_base_url: asString(value.permalink_base_url),
        permalink_slug: asString(value.permalink_slug),
        uuid,
    }
}

function normalizePackAssets(value: unknown): PackAsset[] {
    if (!Array.isArray(value)) {
        return []
    }

    return value
        .map(normalizePackAsset)
        .filter((entry): entry is PackAsset => Boolean(entry))
}

function normalizeSampleAsset(value: unknown): SampleAsset | null {
    if (!isRecord(value)) {
        return null
    }

    const uuid = asString(value.uuid)
    const name = asString(value.name)
    const assetCategorySlug = asString(value.asset_category_slug)
    const files = normalizeAssetFiles(value.files)
    const parents = isRecord(value.parents) ? value.parents : {}
    const parentItems = normalizePackAssets(parents.items)

    if (
        !uuid ||
        !name ||
        !VALID_CATEGORIES.has(assetCategorySlug as AssetCategorySlug) ||
        files.length === 0 ||
        parentItems.length === 0
    ) {
        return null
    }

    return {
        __typename: asString(value.__typename, "SampleAsset"),
        asset_category_slug: assetCategorySlug as AssetCategorySlug,
        asset_prices: normalizeAssetPrices(value.asset_prices),
        asset_type_slug: "sample",
        bpm: asNullableFiniteNumber(value.bpm) ?? undefined,
        chord_type: asNullableString(value.chord_type) ?? undefined,
        duration: Math.max(0, asFiniteNumber(value.duration, 0)),
        files,
        key: asNullableString(value.key) ?? undefined,
        name,
        parents: {
            __typename: asString(parents.__typename, "AssetParentConnection"),
            items: parentItems,
        },
        tags: normalizeAssetTags(value.tags),
        uuid,
    }
}

function normalizeFailedQueueSample(
    value: unknown,
): PersistentImportQueueFailedSample | null {
    if (!isRecord(value)) {
        return null
    }

    const sampleAsset = normalizeSampleAsset(value.sampleAsset)
    if (!sampleAsset) {
        return null
    }

    return {
        error: asString(value.error),
        phase: value.phase === "insert" ? "insert" : "save",
        sampleAsset,
    }
}

function normalizeFailedQueueSamples(value: unknown) {
    if (!Array.isArray(value)) {
        return []
    }

    const seenSampleIds = new Set<string>()
    const failedSamples: PersistentImportQueueFailedSample[] = []

    for (const item of value) {
        const failedSample = normalizeFailedQueueSample(item)
        if (!failedSample || seenSampleIds.has(failedSample.sampleAsset.uuid)) {
            continue
        }

        seenSampleIds.add(failedSample.sampleAsset.uuid)
        failedSamples.push(failedSample)
    }

    return failedSamples
}

export function createFailedQueueSampleSnapshots(
    failedSamples: Array<{
        error: Error
        phase: "insert" | "save"
        sampleAsset: SampleAsset
    }>,
): PersistentImportQueueFailedSample[] {
    return normalizeFailedQueueSamples(
        failedSamples.map((failedSample) => ({
            error: failedSample.error.message,
            phase: failedSample.phase,
            sampleAsset: failedSample.sampleAsset,
        })),
    )
}

function parseNullableNumberText(value: string, label: string) {
    const normalizedValue = value.trim()
    if (!normalizedValue) {
        return null
    }

    const parsed = Number.parseInt(normalizedValue, 10)
    if (!Number.isFinite(parsed) || parsed < 0) {
        throw new Error(`${label} must be a positive number.`)
    }

    return parsed
}

function parseQueueSort(value: AssetSortType) {
    return VALID_SORTS.has(value) ? value : DEFAULT_SORT
}

function parseQueueOrder(value: SortOrder) {
    return VALID_ORDERS.has(value) ? value : DEFAULT_ORDER
}

function parseQueueCategory(value: AssetCategorySlug | "") {
    return value && VALID_CATEGORIES.has(value) ? value : null
}

function parseQueueStatus(value: unknown): ImportQueueEntryStatus {
    switch (value) {
        case "cancelled":
        case "done":
        case "failed":
        case "queued":
        case "running":
            return value
        default:
            return "queued"
    }
}

function parseSortOrder(value: unknown): SortOrder {
    return value === "ASC" || value === "DESC" ? value : DEFAULT_ORDER
}

function normalizeQuerySnapshot(value: unknown): AssetQuerySnapshot | null {
    if (!isRecord(value)) {
        return null
    }

    return {
        asset_category_slug: asNullableString(
            value.asset_category_slug,
        ) as AssetCategorySlug | null,
        bpm: asNullableString(value.bpm),
        chord_type: asNullableString(value.chord_type) as ChordType | null,
        excluded_tags: asStringArray(value.excluded_tags),
        key: asNullableString(value.key) as Key | null,
        max_bpm: asNullableFiniteNumber(value.max_bpm),
        min_bpm: asNullableFiniteNumber(value.min_bpm),
        order: parseSortOrder(value.order),
        query: asString(value.query),
        random_seed: asString(value.random_seed, "0"),
        sort: asString(value.sort, DEFAULT_SORT) as AssetSortType,
        tag_labels: asStringRecord(value.tag_labels),
        tags: asStringArray(value.tags),
    }
}

function normalizeInsertTarget(value: unknown): SplicerrInsertTarget | null {
    if (!isRecord(value)) {
        return null
    }

    const trackGuid = asString(value.trackGuid)
    if (!trackGuid) {
        return null
    }

    return {
        cursorPosition: asFiniteNumber(value.cursorPosition, 0),
        projectPath: asNullableString(value.projectPath),
        trackGuid,
        trackIndex: asFiniteNumber(value.trackIndex, -1),
        trackName: asString(value.trackName, "Track"),
    }
}

export function createImportQueueEntryTitle(querySnapshot: AssetQuerySnapshot) {
    return (
        querySnapshot.query.trim() ||
        (querySnapshot.asset_category_slug
            ? `Category: ${querySnapshot.asset_category_slug}`
            : "All samples")
    )
}

export function createImportQueueEntrySummary(count: number) {
    return `${count} file${count === 1 ? "" : "s"} with current filters`
}

function createStatusDetail(status: ImportQueueEntryStatus) {
    switch (status) {
        case "cancelled":
            return "Cancelled before finishing."
        case "done":
            return "Completed."
        case "failed":
            return "Queued import failed."
        case "running":
            return "Processing..."
        case "queued":
        default:
            return "Waiting to run..."
    }
}

export function normalizePersistentImportQueueEntry(
    value: unknown,
    options: { restoreInterrupted?: boolean } = {},
): PersistentImportQueueEntry | null {
    if (!isRecord(value)) {
        return null
    }

    const id = asString(value.id)
    const querySnapshot = normalizeQuerySnapshot(value.querySnapshot)
    const insertTarget = normalizeInsertTarget(value.insertTarget)

    if (!id || !querySnapshot || !insertTarget) {
        return null
    }

    const count = Math.max(1, Math.floor(asFiniteNumber(value.count, 1)))
    const originalStatus = parseQueueStatus(value.status)
    const status =
        options.restoreInterrupted && originalStatus === "running"
            ? "failed"
            : originalStatus
    const interrupted =
        options.restoreInterrupted && originalStatus === "running"

    return {
        count,
        error: interrupted
            ? INTERRUPTED_QUEUE_DETAIL
            : asString(value.error),
        failedSamples: interrupted
            ? []
            : normalizeFailedQueueSamples(value.failedSamples),
        id,
        insertTarget,
        insertedCount: Math.max(
            0,
            Math.floor(asFiniteNumber(value.insertedCount, 0)),
        ),
        querySnapshot,
        resolvedCount:
            value.resolvedCount === null
                ? null
                : Math.max(0, Math.floor(asFiniteNumber(value.resolvedCount, 0))),
        status,
        statusDetail: interrupted
            ? INTERRUPTED_QUEUE_DETAIL
            : asString(value.statusDetail, createStatusDetail(status)),
        summary: asString(value.summary, createImportQueueEntrySummary(count)),
        title: asString(value.title, createImportQueueEntryTitle(querySnapshot)),
    }
}

export function normalizePersistentImportQueueEntries(
    entries: unknown,
    options: { restoreInterrupted?: boolean } = {},
) {
    if (!Array.isArray(entries)) {
        return []
    }

    return entries
        .map((entry) => normalizePersistentImportQueueEntry(entry, options))
        .filter((entry): entry is PersistentImportQueueEntry => Boolean(entry))
}

export function createPersistentImportQueueDocument(
    entries: PersistentImportQueueEntry[],
): PersistentImportQueueDocument {
    return {
        entries: normalizePersistentImportQueueEntries(entries),
        version: IMPORT_QUEUE_DOCUMENT_VERSION,
    }
}

export function createImportQueuePresetDocument(
    entries: PersistentImportQueueEntry[],
    options: { name?: string; now?: Date } = {},
): ImportQueuePresetDocument {
    return {
        compatibility: {
            minReaderVersion: MIN_SUPPORTED_IMPORT_QUEUE_PRESET_VERSION,
            writerVersion: IMPORT_QUEUE_PRESET_VERSION,
        },
        createdAt: (options.now ?? new Date()).toISOString(),
        entries: normalizePersistentImportQueueEntries(entries).map((entry) => ({
            ...entry,
            failedSamples: [],
        })),
        kind: IMPORT_QUEUE_PRESET_KIND,
        name: options.name ?? "Splicerr Queue Preset",
        version: IMPORT_QUEUE_PRESET_VERSION,
    }
}

export function serializeImportQueuePreset(
    entries: PersistentImportQueueEntry[],
    options: { name?: string; now?: Date } = {},
) {
    return JSON.stringify(createImportQueuePresetDocument(entries, options), null, 2)
}

export function parsePersistentImportQueueText(text: string) {
    try {
        const parsed = JSON.parse(text)
        const entries = Array.isArray(parsed)
            ? parsed
            : isRecord(parsed)
              ? parsed.entries
              : []

        return normalizePersistentImportQueueEntries(entries, {
            restoreInterrupted: true,
        })
    } catch {
        return []
    }
}

function assertSupportedImportQueuePresetDocument(parsed: unknown) {
    if (Array.isArray(parsed) || !isRecord(parsed)) {
        return
    }

    if (
        typeof parsed.kind === "string" &&
        parsed.kind !== IMPORT_QUEUE_PRESET_KIND
    ) {
        throw new Error("This JSON file is not a Splicerr queue preset.")
    }

    const compatibility = isRecord(parsed.compatibility)
        ? parsed.compatibility
        : {}
    const presetVersion = asFiniteVersion(
        parsed.version,
        MIN_SUPPORTED_IMPORT_QUEUE_PRESET_VERSION,
    )
    const minReaderVersion = asFiniteVersion(
        compatibility.minReaderVersion,
        MIN_SUPPORTED_IMPORT_QUEUE_PRESET_VERSION,
    )

    if (
        presetVersion > IMPORT_QUEUE_PRESET_VERSION ||
        minReaderVersion > IMPORT_QUEUE_PRESET_VERSION
    ) {
        throw new Error(
            `Queue preset version ${presetVersion} requires Splicerr preset reader ${minReaderVersion}, but this build supports up to ${IMPORT_QUEUE_PRESET_VERSION}.`,
        )
    }
}

export function parseImportQueuePresetText(text: string) {
    try {
        const parsed = JSON.parse(text)
        assertSupportedImportQueuePresetDocument(parsed)
        const entries = Array.isArray(parsed)
            ? parsed
            : isRecord(parsed)
              ? parsed.entries
              : []

        return normalizePersistentImportQueueEntries(entries)
    } catch (error) {
        if (error instanceof SyntaxError) {
            return []
        }

        throw error
    }
}

export function createQueuePresetTrackKey(entry: PersistentImportQueueEntry) {
    const sourceGuid = entry.insertTarget.trackGuid.trim()
    if (sourceGuid) {
        return sourceGuid
    }

    return [
        entry.insertTarget.trackName.trim() || "Track",
        entry.insertTarget.trackIndex,
    ].join(":")
}

export function createQueuePresetTrackRequests(
    entries: PersistentImportQueueEntry[],
): QueuePresetTrackRequest[] {
    const requestsByKey = new Map<string, QueuePresetTrackRequest>()

    entries.forEach((entry, entryIndex) => {
        const sourceTrackKey = createQueuePresetTrackKey(entry)
        if (requestsByKey.has(sourceTrackKey)) {
            return
        }

        const fallbackTrackIndex =
            entry.insertTarget.trackIndex > 0
                ? entry.insertTarget.trackIndex
                : entryIndex + 1
        const trackName =
            entry.insertTarget.trackName.trim() ||
            `Track ${fallbackTrackIndex}`

        requestsByKey.set(sourceTrackKey, {
            cursorPosition: Math.max(0, entry.insertTarget.cursorPosition),
            sourceTrackGuid: entry.insertTarget.trackGuid,
            sourceTrackKey,
            trackIndex: fallbackTrackIndex,
            trackName,
        })
    })

    return [...requestsByKey.values()].sort((left, right) => {
        const byTrackIndex = left.trackIndex - right.trackIndex
        return byTrackIndex === 0
            ? left.sourceTrackKey.localeCompare(right.sourceTrackKey)
            : byTrackIndex
    })
}

export function createImportQueueEditDraft(
    entry: PersistentImportQueueEntry,
): ImportQueueEditDraft {
    return {
        asset_category_slug: entry.querySnapshot.asset_category_slug ?? "",
        bpm: entry.querySnapshot.bpm ?? "",
        chord_type: entry.querySnapshot.chord_type ?? "",
        count: entry.count.toString(),
        excluded_tags: [...entry.querySnapshot.excluded_tags],
        id: entry.id,
        insertTarget: { ...entry.insertTarget },
        key: entry.querySnapshot.key ?? "",
        max_bpm: entry.querySnapshot.max_bpm?.toString() ?? "",
        min_bpm: entry.querySnapshot.min_bpm?.toString() ?? "",
        order: entry.querySnapshot.order,
        query: entry.querySnapshot.query,
        random_seed: entry.querySnapshot.random_seed,
        sort: entry.querySnapshot.sort,
        tagLabels: { ...entry.querySnapshot.tag_labels },
        tags: [...entry.querySnapshot.tags],
        title: entry.title,
    }
}

export function applyImportQueueEditDraft(
    entry: PersistentImportQueueEntry,
    draft: ImportQueueEditDraft,
): PersistentImportQueueEntry {
    const parsedCount = Number.parseInt(draft.count.trim(), 10)
    if (!Number.isFinite(parsedCount) || parsedCount < 1) {
        throw new Error("File count must be at least 1.")
    }

    const count = Math.floor(parsedCount)
    const tags = uniqueStringList(draft.tags)
    const excludedTags = uniqueStringList(draft.excluded_tags).filter(
        (tagId) => !tags.includes(tagId),
    )
    const activeTagIds = new Set([...tags, ...excludedTags])
    const tagLabels = Object.fromEntries(
        Object.entries(draft.tagLabels).filter(
            ([tagId, label]) => activeTagIds.has(tagId) && label.trim(),
        ),
    )
    const querySnapshot: AssetQuerySnapshot = {
        ...entry.querySnapshot,
        asset_category_slug: parseQueueCategory(draft.asset_category_slug),
        bpm: draft.bpm.trim() || null,
        chord_type: draft.chord_type || null,
        excluded_tags: excludedTags,
        key: draft.key || null,
        max_bpm: parseNullableNumberText(draft.max_bpm, "Max BPM"),
        min_bpm: parseNullableNumberText(draft.min_bpm, "Min BPM"),
        order: parseQueueOrder(draft.order),
        query: draft.query.trim(),
        random_seed: draft.random_seed.trim() || "0",
        sort: parseQueueSort(draft.sort),
        tag_labels: tagLabels,
        tags,
    }
    const title = draft.title.trim() || createImportQueueEntryTitle(querySnapshot)

    return {
        ...entry,
        count,
        error: "",
        failedSamples: [],
        insertTarget: { ...draft.insertTarget },
        insertedCount: 0,
        querySnapshot,
        resolvedCount: null,
        status: "queued",
        statusDetail: "Edited. Waiting to run...",
        summary: createImportQueueEntrySummary(count),
        title,
    }
}

export function createImportedQueuePresetEntries(
    entries: PersistentImportQueueEntry[],
    options: {
        createId: () => string
        resolveInsertTarget: (
            entry: PersistentImportQueueEntry,
            index: number,
        ) => SplicerrInsertTarget
    },
) {
    return entries.map((entry, index) => {
        const insertTarget = options.resolveInsertTarget(entry, index)

        return {
            ...entry,
            error: "",
            failedSamples: [],
            id: options.createId(),
            insertTarget,
            insertedCount: 0,
            resolvedCount: null,
            status: "queued" as const,
            statusDetail: "Loaded from preset. Waiting to run...",
            summary: createImportQueueEntrySummary(entry.count),
            title: entry.title || createImportQueueEntryTitle(entry.querySnapshot),
        }
    })
}
