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
