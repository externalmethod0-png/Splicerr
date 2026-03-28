import { getReaperApi } from "./native-bridge"

export async function openUrl(url: string) {
    const api = getReaperApi()
    if (api?.OpenExternal) {
        return await api.OpenExternal(url)
    }

    window.open(url, "_blank", "noopener,noreferrer")
    return true
}
