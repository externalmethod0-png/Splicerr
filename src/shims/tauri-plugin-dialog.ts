import { getReaperApi } from "./native-bridge"

export interface OpenDialogOptions {
    directory?: boolean
    multiple?: boolean
}

export async function open(_options?: OpenDialogOptions): Promise<string | null> {
    void _options
    const api = getReaperApi()
    if (api?.PickDirectory) {
        return await api.PickDirectory()
    }

    return null
}
