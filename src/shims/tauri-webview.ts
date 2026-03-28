import { getReaperApi } from "./native-bridge"

export function getCurrentWebview() {
    return {
        async setZoom(zoom: number) {
            const api = getReaperApi()
            if (api?.SetWebviewZoom) {
                return await api.SetWebviewZoom(zoom)
            }

            return false
        },
    }
}
