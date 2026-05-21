export interface SplicerrNativeHttpRequest {
    body?: string
    headers?: Record<string, string>
    method?: string
    responseType?: "arrayBuffer" | "text"
    timeoutMs?: number
    url: string
}

export interface SplicerrNativeHttpResponse {
    bodyBase64?: string
    bodyText?: string
    headers?: Record<string, string>
    ok: boolean
    status: number
}

export interface SplicerrNativeFileStat {
    isDirectory: boolean
    isFile: boolean
}

export interface SplicerrLoopFitContext {
    confidence: number
    key: string | null
    chordType: string | null
    noteCount: number
    projectPath: string | null
    source: string
    tempoBpm: number | null
}

export interface SplicerrInsertTarget {
    cursorPosition: number
    projectPath: string | null
    trackGuid: string
    trackIndex: number
    trackName: string
}

export interface SplicerrPresetTrackRequest {
    cursorPosition: number
    sourceTrackGuid: string
    trackIndex: number
    trackName: string
}

export interface SplicerrFrontendRuntime {
    insertSampleIntoProject: (sampleId: string) => Promise<boolean>
    previewSample: (sampleId: string) => Promise<boolean>
    saveSampleToProjectMedia: (sampleId: string) => Promise<string>
    startSampleDrag: (sampleId: string) => Promise<boolean>
    stopSamplePreview: () => Promise<boolean>
}

export interface SplicerrFrontendTestApi {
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

export interface SplicerrBridgeRuntime {
    FileExists?: (path: string) => Promise<boolean>
    FileMkdir?: (path: string) => Promise<boolean>
    FileReadBinary?: (path: string) => Promise<string>
    FileReadText?: (path: string) => Promise<string>
    FileStat?: (path: string) => Promise<SplicerrNativeFileStat>
    FileWriteBinary?: (path: string, dataBase64: string) => Promise<boolean>
    FileWriteText?: (path: string, text: string) => Promise<boolean>
    CaptureInsertTarget?: () => Promise<SplicerrInsertTarget>
    CreatePresetInsertTargets?: (
        tracks: SplicerrPresetTrackRequest[],
    ) => Promise<SplicerrInsertTarget[]>
    GetProjectPath?: () => Promise<string>
    GetLoopFitContext?: () => Promise<SplicerrLoopFitContext>
    GetSoundBrowserSnapshot?: () => Promise<{
        projectMediaDirectory?: string
        projectPath?: string
    }>
    HttpRequest?: (
        request: SplicerrNativeHttpRequest,
    ) => Promise<SplicerrNativeHttpResponse>
    InsertMediaFile?: (path: string) => Promise<boolean>
    OpenExternal?: (url: string) => Promise<boolean>
    PickDirectory?: () => Promise<string | null>
    PrepareInsertTarget?: (target: SplicerrInsertTarget) => Promise<boolean>
    RegisterProjectMediaFile?: (path: string) => Promise<boolean>
    SetWebviewZoom?: (zoom: number) => Promise<boolean>
    StartFileDrag?: (paths: string[], iconPath?: string) => Promise<boolean>
}

declare global {
    interface Window {
        ReaperAPI?: SplicerrBridgeRuntime
        SplicerrRuntime?: SplicerrFrontendRuntime
        SplicerrTestApi?: SplicerrFrontendTestApi
    }
}

export {}
