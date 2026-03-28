export interface ReaSoundsNativeHttpRequest {
    body?: string
    headers?: Record<string, string>
    method?: string
    responseType?: "arrayBuffer" | "text"
    url: string
}

export interface ReaSoundsNativeHttpResponse {
    bodyBase64?: string
    bodyText?: string
    headers?: Record<string, string>
    ok: boolean
    status: number
}

export interface ReaSoundsNativeFileStat {
    isDirectory: boolean
    isFile: boolean
}

export interface ReaSoundsLoopFitContext {
    confidence: number
    key: string | null
    chordType: string | null
    noteCount: number
    projectPath: string | null
    source: string
    tempoBpm: number | null
}

export interface ReaSoundsFrontendRuntime {
    insertSampleIntoProject: (sampleId: string) => Promise<boolean>
    previewSample: (sampleId: string) => Promise<boolean>
    saveSampleToProjectMedia: (sampleId: string) => Promise<string>
    startSampleDrag: (sampleId: string) => Promise<boolean>
    stopSamplePreview: () => Promise<boolean>
}

export interface ReaSoundsFrontendTestApi {
    getState: () => Promise<{
        assetsLoading: boolean
        currentSampleUuid: string | null
        fetchError: string | null
        resultCount: number
        samplesDir: string | null
    }>
    runSmoke: (options?: {
        query?: string
        timeoutMs?: number
    }) => Promise<{
        previewError: string | null
        previewOk: boolean
        projectSamplesDir: string | null
        query: string
        resultCount: number
        sampleName: string
        sampleUuid: string
        savedPath: string
        totalRecords: number
    }>
}

export interface ReaSoundsBridgeRuntime {
    FileExists?: (path: string) => Promise<boolean>
    FileMkdir?: (path: string) => Promise<boolean>
    FileReadBinary?: (path: string) => Promise<string>
    FileReadText?: (path: string) => Promise<string>
    FileStat?: (path: string) => Promise<ReaSoundsNativeFileStat>
    FileWriteBinary?: (path: string, dataBase64: string) => Promise<boolean>
    FileWriteText?: (path: string, text: string) => Promise<boolean>
    GetProjectPath?: () => Promise<string>
    GetLoopFitContext?: () => Promise<ReaSoundsLoopFitContext>
    GetSoundBrowserSnapshot?: () => Promise<{
        projectMediaDirectory?: string
        projectPath?: string
    }>
    HttpRequest?: (
        request: ReaSoundsNativeHttpRequest,
    ) => Promise<ReaSoundsNativeHttpResponse>
    InsertMediaFile?: (path: string) => Promise<boolean>
    OpenExternal?: (url: string) => Promise<boolean>
    PickDirectory?: () => Promise<string | null>
    RegisterProjectMediaFile?: (path: string) => Promise<boolean>
    SetWebviewZoom?: (zoom: number) => Promise<boolean>
    StartFileDrag?: (paths: string[], iconPath?: string) => Promise<boolean>
}

declare global {
    interface Window {
        ReaperAPI?: ReaSoundsBridgeRuntime
        ReaSoundsRuntime?: ReaSoundsFrontendRuntime
        ReaSoundsTestApi?: ReaSoundsFrontendTestApi
    }
}

export {}
