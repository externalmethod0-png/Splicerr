import type {
    SplicerrBridgeRuntime,
    SplicerrInsertTarget,
    SplicerrNativeFileStat,
    SplicerrNativeHttpResponse,
    SplicerrLoopFitContext,
    SplicerrPresetTrackRequest,
} from "../types/reaper-bridge"
import { createCancelledError, throwIfAborted } from "../lib/shared/cancellation"

const memoryFiles = new Map<string, Uint8Array>()
const memoryDirectories = new Set<string>()
const nativeHttpQueue: Array<() => Promise<void>> = []
const DEFAULT_SAMPLES_DIRECTORY = "C:\\Splicerr"
const MAX_NATIVE_HTTP_CONCURRENCY = 4
const NATIVE_HTTP_BRIDGE_TIMEOUT_MS = 120_000

let nativeHttpActiveCount = 0

export function getReaperApi(): SplicerrBridgeRuntime | undefined {
    return window.ReaperAPI
}

export async function waitForReaperApiAvailability(timeoutMs = 10000) {
    const existingApi = getReaperApi()
    if (existingApi) {
        return existingApi
    }

    const browserWindow = window as Window & {
        chrome?: { webview?: unknown }
        webkit?: { messageHandlers?: { splicerrBridge?: unknown } }
    }

    const hasNativeTransport =
        Boolean(browserWindow.chrome?.webview) ||
        Boolean(browserWindow.webkit?.messageHandlers?.splicerrBridge)

    if (!hasNativeTransport) {
        return undefined
    }

    return await new Promise<SplicerrBridgeRuntime | undefined>((resolve) => {
        let settled = false

        const cleanup = () => {
            document.removeEventListener("reaperapi-ready", handleReady)
            document.removeEventListener(
                "reaperapi-unavailable",
                handleUnavailable,
            )
            window.clearTimeout(timeoutId)
        }

        const finish = () => {
            if (settled) {
                return
            }

            settled = true
            cleanup()
            resolve(getReaperApi())
        }

        const handleReady = () => finish()
        const handleUnavailable = () => finish()
        const timeoutId = window.setTimeout(finish, timeoutMs)

        document.addEventListener("reaperapi-ready", handleReady)
        document.addEventListener("reaperapi-unavailable", handleUnavailable)
    })
}

export function normalizeWindowsPath(path: string) {
    return path.replaceAll("/", "\\")
}

export function joinWindowsPath(...parts: string[]) {
    const filtered = parts.filter(Boolean)
    if (filtered.length === 0) {
        return ""
    }

    return filtered
        .map((part, index) => {
            const normalized = normalizeWindowsPath(part)
            if (index === 0) {
                return normalized.replace(/[\\]+$/, "")
            }

            return normalized.replace(/^[\\]+/, "").replace(/[\\]+$/, "")
        })
        .join("\\")
}

export function dirname(path: string) {
    const normalized = normalizeWindowsPath(path)
    const lastSlash = normalized.lastIndexOf("\\")
    if (lastSlash === -1) {
        return ""
    }
    return normalized.slice(0, lastSlash)
}

export function isAbsolutePath(path: string) {
    return /^[A-Za-z]:\\/.test(normalizeWindowsPath(path))
}

export function getDefaultSamplesDirectory() {
    return DEFAULT_SAMPLES_DIRECTORY
}

export async function getSavedProjectMediaDirectory() {
    const api = await waitForReaperApiAvailability()

    try {
        const snapshot = await api?.GetSoundBrowserSnapshot?.()
        if (snapshot?.projectMediaDirectory) {
            return snapshot.projectMediaDirectory
        }
    } catch (error) {
        console.warn("Failed to read project media directory snapshot", error)
    }

    try {
        const projectPath = await api?.GetProjectPath?.()
        if (projectPath) {
            return joinWindowsPath(dirname(projectPath), "Media", "Splicerr")
        }
    } catch (error) {
        console.warn("Failed to derive project media directory from project path", error)
    }

    return null
}

export async function getProjectMediaDirectory() {
    return (await getSavedProjectMediaDirectory()) ?? getDefaultSamplesDirectory()
}

export async function getLoopFitContext(): Promise<SplicerrLoopFitContext | null> {
    const api = await waitForReaperApiAvailability()
    if (!api?.GetLoopFitContext) {
        return null
    }

    return await api.GetLoopFitContext()
}

export async function captureInsertTarget(): Promise<SplicerrInsertTarget | null> {
    const api = await waitForReaperApiAvailability()
    if (!api?.CaptureInsertTarget) {
        return null
    }

    return await api.CaptureInsertTarget()
}

export async function prepareInsertTarget(target: SplicerrInsertTarget) {
    const api = await waitForReaperApiAvailability()
    if (!api?.PrepareInsertTarget) {
        return false
    }

    return await api.PrepareInsertTarget(target)
}

export async function createPresetInsertTargets(
    tracks: SplicerrPresetTrackRequest[],
) {
    const api = await waitForReaperApiAvailability()
    if (!api?.CreatePresetInsertTargets) {
        return null
    }

    return await api.CreatePresetInsertTargets(tracks)
}

export async function getAppConfigDirectory() {
    return joinWindowsPath(await getProjectMediaDirectory(), ".splicerr-config")
}

export async function getAppCacheDirectory() {
    return joinWindowsPath(await getProjectMediaDirectory(), ".splicerr-cache")
}

export function encodeBase64(data: Uint8Array) {
    let binary = ""
    data.forEach((value) => {
        binary += String.fromCharCode(value)
    })
    return btoa(binary)
}

export function decodeBase64(dataBase64: string) {
    const binary = atob(dataBase64)
    return Uint8Array.from(binary, (char) => char.charCodeAt(0))
}

function normalizeRequestHeaders(
    headers?: HeadersInit,
): Record<string, string> {
    if (!headers) {
        return {}
    }

    if (headers instanceof Headers) {
        return Object.fromEntries(headers.entries())
    }

    if (Array.isArray(headers)) {
        return Object.fromEntries(
            headers.map(([key, value]) => [key, String(value)]),
        )
    }

    return Object.fromEntries(
        Object.entries(headers).map(([key, value]) => [key, String(value)]),
    )
}

function drainNativeHttpQueue() {
    while (
        nativeHttpActiveCount < MAX_NATIVE_HTTP_CONCURRENCY &&
        nativeHttpQueue.length > 0
    ) {
        const runRequest = nativeHttpQueue.shift()
        if (!runRequest) {
            continue
        }

        nativeHttpActiveCount += 1
        void runRequest().finally(() => {
            nativeHttpActiveCount -= 1
            drainNativeHttpQueue()
        })
    }
}

function enqueueNativeHttpRequest<T>(
    task: () => Promise<T>,
    signal?: AbortSignal | null,
) {
    throwIfAborted(signal)

    return new Promise<T>((resolve, reject) => {
        let settled = false

        const cleanup = () => {
            signal?.removeEventListener("abort", handleAbort)
        }

        const settleResolve = (value: T) => {
            if (settled) {
                return
            }

            settled = true
            cleanup()
            resolve(value)
        }

        const settleReject = (reason: unknown) => {
            if (settled) {
                return
            }

            settled = true
            cleanup()
            reject(reason)
        }

        const handleAbort = () => {
            settleReject(createCancelledError())
        }

        signal?.addEventListener("abort", handleAbort, { once: true })
        nativeHttpQueue.push(async () => {
            if (signal?.aborted) {
                settleReject(createCancelledError())
                return
            }

            try {
                const result = await task()
                if (signal?.aborted) {
                    settleReject(createCancelledError())
                    return
                }

                settleResolve(result)
            } catch (error) {
                settleReject(error)
            }
        })

        drainNativeHttpQueue()
    })
}

function shouldUseNativeHttp(input: string) {
    const normalized = input.trim().toLowerCase()
    return (
        normalized.startsWith("https://") || normalized.startsWith("http://")
    )
}

export async function httpRequest(
    input: string,
    init: RequestInit = {},
): Promise<Response> {
    throwIfAborted(init.signal)
    const api = getReaperApi()
    const nativeHttpRequest = api?.HttpRequest
    const shouldAttemptNativeFallback =
        Boolean(nativeHttpRequest) && shouldUseNativeHttp(input)

    try {
        const response = await window.fetch(input, init)
        throwIfAborted(init.signal)
        return response
    } catch (browserError) {
        throwIfAborted(init.signal)
        if (!shouldAttemptNativeFallback) {
            throw browserError
        }

        console.warn(
            "Browser fetch failed, falling back to native HTTP",
            input,
            browserError,
        )
    }

    if (nativeHttpRequest && shouldUseNativeHttp(input)) {
        return await enqueueNativeHttpRequest(async () => {
            throwIfAborted(init.signal)
            const requestBody =
                typeof init.body === "string"
                    ? init.body
                    : init.body instanceof URLSearchParams
                      ? init.body.toString()
                      : undefined

            const nativeResponse: SplicerrNativeHttpResponse =
                await nativeHttpRequest({
                    body: requestBody,
                    headers: normalizeRequestHeaders(init.headers),
                    method: init.method ?? "GET",
                    responseType: "arrayBuffer",
                    timeoutMs: NATIVE_HTTP_BRIDGE_TIMEOUT_MS,
                    url: input,
                })
            throwIfAborted(init.signal)

            const body =
                nativeResponse.bodyBase64 != null
                    ? decodeBase64(nativeResponse.bodyBase64)
                    : nativeResponse.bodyText ?? ""

            return new Response(body, {
                headers: nativeResponse.headers,
                status: nativeResponse.status,
            })
        }, init.signal)
    }

    const response = await window.fetch(input, init)
    throwIfAborted(init.signal)
    return response
}

export async function fileExists(path: string) {
    const api = getReaperApi()
    if (api?.FileExists) {
        return await api.FileExists(path)
    }

    return memoryFiles.has(path) || memoryDirectories.has(path)
}

export async function fileMkdir(path: string) {
    const api = getReaperApi()
    if (api?.FileMkdir) {
        return await api.FileMkdir(path)
    }

    memoryDirectories.add(path)
    return true
}

export async function fileReadBinary(path: string) {
    const api = getReaperApi()
    if (api?.FileReadBinary) {
        return decodeBase64(await api.FileReadBinary(path))
    }

    return memoryFiles.get(path) ?? new Uint8Array()
}

export async function fileReadText(path: string) {
    const api = getReaperApi()
    if (api?.FileReadText) {
        return await api.FileReadText(path)
    }

    return localStorage.getItem(`splicerr:text:${path}`) ?? ""
}

export async function fileWriteBinary(path: string, data: Uint8Array) {
    const api = getReaperApi()
    if (api?.FileWriteBinary) {
        return await api.FileWriteBinary(path, encodeBase64(data))
    }

    memoryFiles.set(path, data)
    memoryDirectories.add(dirname(path))
    return true
}

export async function fileWriteText(path: string, text: string) {
    const api = getReaperApi()
    if (api?.FileWriteText) {
        return await api.FileWriteText(path, text)
    }

    localStorage.setItem(`splicerr:text:${path}`, text)
    memoryDirectories.add(dirname(path))
    return true
}

export async function fileStat(path: string): Promise<SplicerrNativeFileStat> {
    const api = getReaperApi()
    if (api?.FileStat) {
        return await api.FileStat(path)
    }

    return {
        isDirectory: memoryDirectories.has(path),
        isFile: memoryFiles.has(path),
    }
}

export async function insertMediaFile(path: string) {
    const api = getReaperApi()
    if (api?.InsertMediaFile) {
        return await api.InsertMediaFile(path)
    }

    return false
}

export async function registerProjectMediaFile(path: string) {
    const api = getReaperApi()
    if (api?.RegisterProjectMediaFile) {
        return await api.RegisterProjectMediaFile(path)
    }

    return false
}
