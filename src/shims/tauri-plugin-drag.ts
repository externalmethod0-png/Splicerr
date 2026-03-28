import { getReaperApi } from "./native-bridge"

export async function startDrag({
    icon,
    item,
}: {
    icon?: string
    item: string[]
}) {
    const api = getReaperApi()
    if (api?.StartFileDrag) {
        return await api.StartFileDrag(item, icon)
    }

    return false
}
