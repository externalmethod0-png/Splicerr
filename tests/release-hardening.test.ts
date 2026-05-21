import test from "node:test"
import assert from "node:assert/strict"
import type { SampleAsset } from "../src/lib/splice/types.ts"

import {
    appendUniqueItemsByUuid,
    clampBpmValue,
    createSingleBpmState,
    dedupeItemsByUuid,
    filterItemsByExcludedTags,
    getBpmPresentationState,
    resolveAssetFetchPlan,
    shouldForceDescendingOrder,
} from "../src/lib/shared/release-logic.ts"
import {
    buildPackCoverRelativePath,
    buildSampleRelativePath,
} from "../src/lib/shared/file-paths.ts"
import {
    buildDownloadManifestKey,
    createDownloadManifestEntry,
    createEmptyDownloadManifest,
    findDownloadManifestEntry,
    parseDownloadManifestText,
    upsertDownloadManifestEntry,
} from "../src/lib/shared/download-manifest-logic.ts"
import {
    applyImportQueueEditDraft,
    createFailedQueueSampleSnapshots,
    createImportQueueEditDraft,
    createPersistentImportQueueDocument,
    createImportedQueuePresetEntries,
    createQueuePresetTrackRequests,
    parsePersistentImportQueueText,
    parseImportQueuePresetText,
    serializeImportQueuePreset,
    type PersistentImportQueueEntry,
} from "../src/lib/shared/import-queue-persistence-logic.ts"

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

test("sample paths are flat and use searchable metadata in the file name", () => {
    const relativePath = buildSampleRelativePath({
        asset_category_slug: "loop",
        bpm: 140,
        chord_type: "minor",
        key: "E",
        name: "..\\..\\808 Bass Loop.mp3",
        uuid: "sample-456",
        tags: [
            { label: "Bass" },
            { label: "808" },
            { label: "Trap" },
        ],
    })

    assert.equal(
        relativePath,
        "01. Loop_Bass_808_Trap_Em_140BPM_[808 Bass Loop].wav"
    )
    assert.equal(relativePath.includes(".."), false)
    assert.equal(relativePath.includes("/"), false)
    assert.equal(relativePath.includes("\\"), false)
})

test("sample paths use the requested ordinal to separate batch files", () => {
    assert.notEqual(
        buildSampleRelativePath({
            asset_category_slug: "oneshot",
            bpm: 120,
            name: "Kick.wav",
            uuid: "sample-a",
            tags: [{ label: "Kick" }],
        }),
        buildSampleRelativePath({
            asset_category_slug: "oneshot",
            bpm: 120,
            name: "Kick.wav",
            uuid: "sample-b",
            tags: [{ label: "Kick" }],
        }, {
            ordinal: 2,
        }),
    )
})

test("sample paths omit long source names before Windows path limits", () => {
    const relativePath = buildSampleRelativePath({
        asset_category_slug: "loop",
        bpm: 140,
        chord_type: "minor",
        key: "E",
        name: `${"Very Long Source Name ".repeat(20)}.mp3`,
        uuid: "sample-long",
        tags: [
            { label: "Bass" },
            { label: "808" },
            { label: "Trap" },
        ],
    })

    assert.equal(relativePath, "01. Loop_Bass_808_Trap_Em_140BPM.wav")
    assert.equal(relativePath.includes("["), false)
    assert.equal(relativePath.length <= 160, true)
})

test("filterItemsByExcludedTags removes samples with negative tags", () => {
    assert.deepEqual(
        filterItemsByExcludedTags(
            [
                {
                    uuid: "a",
                    tags: [{ uuid: "bass" }, { uuid: "loop" }],
                },
                {
                    uuid: "b",
                    tags: [{ uuid: "vocal" }],
                },
                {
                    uuid: "c",
                    tags: [],
                },
            ],
            ["vocal"],
        ).map((item) => item.uuid),
        ["a", "c"],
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

test("download manifest keys distinguish basic and rendered variants", () => {
    assert.equal(
        buildDownloadManifestKey("sample-1"),
        "sample-1::basic",
    )
    assert.equal(
        buildDownloadManifestKey("sample-1", "__splicerr-fit_140bpm_E_minor"),
        "sample-1::__splicerr-fit_140bpm_E_minor",
    )
})

test("download manifest upserts by render key", () => {
    const manifest = createEmptyDownloadManifest()
    const sampleAsset = {
        asset_category_slug: "loop",
        asset_type_slug: "sample",
        asset_prices: [],
        bpm: 140,
        chord_type: "minor",
        duration: 1000,
        files: [],
        key: "E",
        name: "808 Bass Loop.mp3",
        parents: {
            __typename: "AssetParentConnection",
            items: [
                {
                    __typename: "PackAsset",
                    files: [],
                    name: "Trap Pack",
                    permalink_base_url: "provider",
                    permalink_slug: "trap-pack",
                    uuid: "pack-1",
                },
            ],
        },
        tags: [
            {
                __typename: "AssetTag",
                label: "Bass",
                uuid: "tag-1",
            },
        ],
        uuid: "sample-1",
        __typename: "SampleAsset",
    } as SampleAsset

    upsertDownloadManifestEntry(
        manifest,
        createDownloadManifestEntry({
            renderKey: buildDownloadManifestKey(sampleAsset.uuid),
            renderMode: "basic",
            renderSuffix: "",
            sampleAsset,
            savedAt: "2026-01-01T00:00:00.000Z",
            savedPath: "C:\\Splicerr\\01. Loop_Bass_Em_140BPM_[808 Bass Loop].wav",
        }),
    )
    upsertDownloadManifestEntry(
        manifest,
        createDownloadManifestEntry({
            renderKey: buildDownloadManifestKey(sampleAsset.uuid),
            renderMode: "basic",
            renderSuffix: "",
            sampleAsset,
            savedAt: "2026-01-01T00:00:01.000Z",
            savedPath: "C:\\Splicerr\\02. Loop_Bass_Em_140BPM_[808 Bass Loop].wav",
        }),
    )

    assert.equal(manifest.entries.length, 1)
    assert.equal(
        findDownloadManifestEntry(
            manifest,
            buildDownloadManifestKey(sampleAsset.uuid),
        )?.fileName,
        "02. Loop_Bass_Em_140BPM_[808 Bass Loop].wav",
    )
})

test("download manifest parser ignores malformed entries", () => {
    const manifest = parseDownloadManifestText(JSON.stringify({
        entries: [
            {
                renderKey: "sample-1::basic",
                sampleName: "Kick.wav",
                sampleUuid: "sample-1",
                savedPath: "C:\\Splicerr\\01. Oneshot_Kick_[Kick].wav",
            },
            {
                sampleUuid: "broken",
            },
        ],
        updatedAt: "2026-01-01T00:00:00.000Z",
        version: 1,
    }))

    assert.equal(manifest.entries.length, 1)
    assert.equal(manifest.entries[0].sampleUuid, "sample-1")
})

function createSampleAsset(overrides: Partial<SampleAsset> = {}): SampleAsset {
    return {
        asset_category_slug: "loop",
        asset_prices: [],
        asset_type_slug: "sample",
        bpm: 140,
        chord_type: "minor",
        duration: 1000,
        files: [
            {
                __typename: "AssetFile",
                asset_file_type_slug: "preview_mp3",
                path: "preview.mp3",
                url: "https://example.test/preview.mp3",
                uuid: "file-1",
            },
        ],
        key: "E",
        name: "808 Bass Loop.mp3",
        parents: {
            __typename: "AssetParentConnection",
            items: [
                {
                    __typename: "PackAsset",
                    files: [],
                    name: "Trap Pack",
                    permalink_base_url: "provider",
                    permalink_slug: "trap-pack",
                    uuid: "pack-1",
                },
            ],
        },
        tags: [
            {
                __typename: "AssetTag",
                label: "Bass",
                uuid: "tag-1",
            },
        ],
        uuid: "sample-1",
        __typename: "SampleAsset",
        ...overrides,
    }
}

function createQueueEntry(
    overrides: Partial<PersistentImportQueueEntry> = {},
): PersistentImportQueueEntry {
    return {
        count: 12,
        error: "",
        failedSamples: [],
        id: "queue-1",
        insertTarget: {
            cursorPosition: 12.5,
            projectPath: "D:\\Songs\\Track.rpp",
            trackGuid: "{TRACK-GUID}",
            trackIndex: 1,
            trackName: "Bass",
        },
        insertedCount: 0,
        querySnapshot: {
            asset_category_slug: "loop",
            bpm: null,
            chord_type: null,
            key: null,
            max_bpm: 150,
            min_bpm: 120,
            order: "DESC",
            query: "808 bass",
            random_seed: "123",
            sort: "relevance",
            tag_labels: {
                "tag-1": "Bass",
                "tag-2": "Trap",
                "tag-neg": "Vocal",
            },
            tags: ["tag-1", "tag-2"],
            excluded_tags: ["tag-neg"],
        },
        resolvedCount: null,
        status: "failed",
        statusDetail: "Queued import failed.",
        summary: "12 files with current filters",
        title: "808 bass",
        ...overrides,
    }
}

test("persistent import queue document preserves filters target count and status", () => {
    const document = createPersistentImportQueueDocument([
        createQueueEntry({
            count: 24,
            insertedCount: 3,
            status: "failed",
        }),
    ])

    const [entry] = parsePersistentImportQueueText(JSON.stringify(document))

    assert.equal(entry.count, 24)
    assert.equal(entry.status, "failed")
    assert.equal(entry.insertedCount, 3)
    assert.equal(entry.querySnapshot.query, "808 bass")
    assert.deepEqual(entry.querySnapshot.tags, ["tag-1", "tag-2"])
    assert.deepEqual(entry.querySnapshot.excluded_tags, ["tag-neg"])
    assert.equal(entry.querySnapshot.tag_labels["tag-neg"], "Vocal")
    assert.equal(entry.insertTarget.trackGuid, "{TRACK-GUID}")
    assert.equal(entry.insertTarget.trackName, "Bass")
})

test("persistent import queue preserves failed sample retry snapshots", () => {
    const failedSamples = createFailedQueueSampleSnapshots([
        {
            error: new Error("Insert failed"),
            phase: "insert",
            sampleAsset: createSampleAsset({
                name: "Failed Hat.mp3",
                uuid: "failed-sample-1",
            }),
        },
    ])
    const document = createPersistentImportQueueDocument([
        createQueueEntry({
            failedSamples,
            insertedCount: 7,
            status: "failed",
        }),
    ])

    const [entry] = parsePersistentImportQueueText(JSON.stringify(document))

    assert.equal(entry.failedSamples.length, 1)
    assert.equal(entry.failedSamples[0].error, "Insert failed")
    assert.equal(entry.failedSamples[0].phase, "insert")
    assert.equal(entry.failedSamples[0].sampleAsset.uuid, "failed-sample-1")
    assert.equal(entry.failedSamples[0].sampleAsset.name, "Failed Hat.mp3")
})

test("persistent import queue restores interrupted running items as retryable failures", () => {
    const [entry] = parsePersistentImportQueueText(JSON.stringify({
        entries: [
            createQueueEntry({
                error: "",
                status: "running",
                statusDetail: "Caching 1/12...",
            }),
        ],
        version: 1,
    }))

    assert.equal(entry.status, "failed")
    assert.match(entry.statusDetail, /Interrupted/)
    assert.match(entry.error, /Interrupted/)
    assert.deepEqual(entry.failedSamples, [])
})

test("persistent import queue parser ignores malformed entries", () => {
    const entries = parsePersistentImportQueueText(JSON.stringify({
        entries: [
            createQueueEntry(),
            {
                id: "broken",
                querySnapshot: {},
            },
        ],
        version: 1,
    }))

    assert.equal(entries.length, 1)
    assert.equal(entries[0].id, "queue-1")
})

test("queue preset serializes and parses portable entries", () => {
    const presetText = serializeImportQueuePreset([createQueueEntry()], {
        name: "drums",
        now: new Date("2026-01-01T00:00:00.000Z"),
    })
    const entries = parseImportQueuePresetText(presetText)

    assert.equal(entries.length, 1)
    assert.match(presetText, /"compatibility"/)
    assert.match(presetText, /"version": 2/)
    assert.equal(entries[0].querySnapshot.query, "808 bass")
    assert.equal(entries[0].count, 12)
    assert.equal(entries[0].insertTarget.trackName, "Bass")
})

test("queue preset rejects unsupported future versions", () => {
    assert.throws(
        () =>
            parseImportQueuePresetText(JSON.stringify({
                compatibility: {
                    minReaderVersion: 99,
                    writerVersion: 99,
                },
                entries: [createQueueEntry()],
                kind: "splicerr-import-queue-preset",
                version: 99,
            })),
        /supports up to 2/,
    )
})

test("queue preset export strips local failed sample retry snapshots", () => {
    const presetText = serializeImportQueuePreset([
        createQueueEntry({
            failedSamples: createFailedQueueSampleSnapshots([
                {
                    error: new Error("Save failed"),
                    phase: "save",
                    sampleAsset: createSampleAsset({
                        uuid: "local-failed-sample",
                    }),
                },
            ]),
        }),
    ])
    const entries = parseImportQueuePresetText(presetText)

    assert.equal(entries.length, 1)
    assert.deepEqual(entries[0].failedSamples, [])
})

test("queue preset track requests preserve source track layout", () => {
    const requests = createQueuePresetTrackRequests([
        createQueueEntry({
            id: "queue-1",
            insertTarget: {
                cursorPosition: 12.5,
                projectPath: "D:\\Songs\\Track.rpp",
                trackGuid: "{BASS-GUID}",
                trackIndex: 2,
                trackName: "Bass",
            },
        }),
        createQueueEntry({
            id: "queue-2",
            insertTarget: {
                cursorPosition: 0,
                projectPath: "D:\\Songs\\Track.rpp",
                trackGuid: "{DRUM-GUID}",
                trackIndex: 1,
                trackName: "Drums",
            },
        }),
        createQueueEntry({
            id: "queue-3",
            insertTarget: {
                cursorPosition: 24,
                projectPath: "D:\\Songs\\Track.rpp",
                trackGuid: "{BASS-GUID}",
                trackIndex: 2,
                trackName: "Bass",
            },
        }),
    ])

    assert.deepEqual(
        requests.map((request) => request.trackName),
        ["Drums", "Bass"],
    )
    assert.deepEqual(
        requests.map((request) => request.sourceTrackGuid),
        ["{DRUM-GUID}", "{BASS-GUID}"],
    )
})

test("queue edit draft updates the saved snapshot and resets runtime status", () => {
    const entry = createQueueEntry({
        error: "Old failure",
        insertedCount: 5,
        resolvedCount: 8,
        status: "failed",
    })
    const draft = createImportQueueEditDraft(entry)
    draft.count = "32"
    draft.query = "tight hat"
    draft.title = ""
    draft.tags = ["hat", "trap", "hat"]
    draft.excluded_tags = ["vocal", "riser"]
    draft.tagLabels = {
        hat: "Hi Hat",
        riser: "Riser",
        trap: "Trap",
        vocal: "Vocal",
    }
    draft.asset_category_slug = "oneshot"
    draft.min_bpm = "90"
    draft.max_bpm = "120"
    draft.insertTarget = {
        cursorPosition: 2,
        projectPath: "D:\\Local\\Edit.rpp",
        trackGuid: "{EDIT-GUID}",
        trackIndex: 4,
        trackName: "Hats",
    }

    const edited = applyImportQueueEditDraft(entry, draft)

    assert.equal(edited.count, 32)
    assert.equal(edited.title, "tight hat")
    assert.equal(edited.status, "queued")
    assert.equal(edited.error, "")
    assert.deepEqual(edited.failedSamples, [])
    assert.equal(edited.insertedCount, 0)
    assert.equal(edited.resolvedCount, null)
    assert.equal(edited.querySnapshot.query, "tight hat")
    assert.deepEqual(edited.querySnapshot.tags, ["hat", "trap"])
    assert.deepEqual(edited.querySnapshot.excluded_tags, ["vocal", "riser"])
    assert.deepEqual(edited.querySnapshot.tag_labels, {
        hat: "Hi Hat",
        riser: "Riser",
        trap: "Trap",
        vocal: "Vocal",
    })
    assert.equal(edited.querySnapshot.asset_category_slug, "oneshot")
    assert.equal(edited.querySnapshot.min_bpm, 90)
    assert.equal(edited.querySnapshot.max_bpm, 120)
    assert.equal(edited.insertTarget.trackGuid, "{EDIT-GUID}")
})

test("imported queue preset entries reset status and bind to created tracks", () => {
    let idCounter = 0
    const localTarget = {
        cursorPosition: 4,
        projectPath: "D:\\Local\\Song.rpp",
        trackGuid: "{LOCAL-GUID}",
        trackIndex: 2,
        trackName: "Local Track",
    }
    const [entry] = createImportedQueuePresetEntries(
        [
            createQueueEntry({
                error: "Old failure",
                id: "remote-id",
                insertedCount: 8,
                status: "failed",
            }),
        ],
        {
            createId: () => `local-${++idCounter}`,
            resolveInsertTarget: () => localTarget,
        },
    )

    assert.equal(entry.id, "local-1")
    assert.equal(entry.status, "queued")
    assert.equal(entry.error, "")
    assert.deepEqual(entry.failedSamples, [])
    assert.equal(entry.insertedCount, 0)
    assert.equal(entry.resolvedCount, null)
    assert.equal(entry.insertTarget.trackGuid, "{LOCAL-GUID}")
    assert.equal(entry.querySnapshot.query, "808 bass")
})
