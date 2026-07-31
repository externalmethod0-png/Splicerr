import type { PackAsset, SampleAsset } from "../splice/types"

const INVALID_PATH_CHARACTERS = /[<>:"/\\|?*]/g
const WINDOWS_RESERVED_NAME = /^(con|prn|aux|nul|com[1-9]|lpt[1-9])$/i

function extractLeafName(value: string) {
    const parts = value
        .split(/[\\/]+/)
        .map((part) => part.trim())
        .filter(Boolean)

    return parts.at(-1) ?? ""
}

function stripUnsafeEdges(value: string) {
    return value.replace(/^[. ]+|[. ]+$/g, "")
}

function replaceInvalidPathCharacters(value: string) {
    return Array.from(value, (character) => {
        const codePoint = character.codePointAt(0) ?? 0
        if (codePoint < 0x20) {
            return "_"
        }

        return character
    })
        .join("")
        .replace(INVALID_PATH_CHARACTERS, "_")
}

function sanitizePathSegment(value: string, fallback: string) {
    const sanitized = stripUnsafeEdges(
        replaceInvalidPathCharacters(extractLeafName(value))
            .replace(/\s+/g, " ")
            .trim(),
    )

    if (!sanitized) {
        return fallback
    }

    if (WINDOWS_RESERVED_NAME.test(sanitized)) {
        return `${fallback}_${sanitized}`
    }

    return sanitized
}

function sanitizeStableId(value: string, fallback: string) {
    const sanitized = value
        .trim()
        .replace(/[^a-zA-Z0-9_-]+/g, "_")
        .replace(/^_+|_+$/g, "")

    return sanitized || fallback
}

function sanitizeOptionalSuffix(value: string) {
    return stripUnsafeEdges(
        replaceInvalidPathCharacters(value.trim()).replace(/\s+/g, "_"),
    )
}

function getSampleDisplayName(sampleAsset: Pick<SampleAsset, "name">) {
    const leafName = extractLeafName(sampleAsset.name)
    const extensionIndex = leafName.lastIndexOf(".")

    if (extensionIndex <= 0) {
        return leafName || sampleAsset.name
    }

    return leafName.slice(0, extensionIndex)
}

export function buildPackDirectoryName(pack: Pick<PackAsset, "name" | "uuid">) {
    const packName = sanitizePathSegment(pack.name, "pack")
    const packId = sanitizeStableId(pack.uuid, "pack")

    return `${packName}__${packId}`
}

export function buildRenderedSampleFileName(
    sampleAsset: Pick<SampleAsset, "name" | "uuid">,
    suffix = "",
) {
    const sampleName = sanitizePathSegment(
        getSampleDisplayName(sampleAsset),
        "sample",
    )
    const sampleId = sanitizeStableId(sampleAsset.uuid, "sample")
    const safeSuffix = sanitizeOptionalSuffix(suffix)

    return `${sampleName}__${sampleId}${safeSuffix}.wav`
}

export function buildSampleRelativePath(
    pack: Pick<PackAsset, "name" | "uuid">,
    sampleAsset: Pick<SampleAsset, "name" | "uuid">,
    suffix = "",
) {
    return `${buildPackDirectoryName(pack)}/${buildRenderedSampleFileName(sampleAsset, suffix)}`
}

export function buildPackCoverRelativePath(pack: Pick<PackAsset, "name" | "uuid">) {
    return `${buildPackDirectoryName(pack)}/cover.jpg`
}
