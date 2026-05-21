import { openUrl } from "../../shims/tauri-plugin-opener"
import { dirname } from "../../shims/native-bridge"

function encodePathSegment(segment: string, index: number) {
    if (index === 0 && /^[A-Za-z]:$/.test(segment)) {
        return segment
    }

    return encodeURIComponent(segment)
}

export function windowsPathToFileUrl(path: string) {
    const normalizedPath = path.replaceAll("\\", "/")

    if (normalizedPath.startsWith("//")) {
        const [, , host, ...rest] = normalizedPath.split("/")
        return `file://${host}/${rest.map(encodeURIComponent).join("/")}`
    }

    return `file:///${normalizedPath
        .split("/")
        .map(encodePathSegment)
        .join("/")}`
}

export async function openFolderForPath(path: string) {
    const folderPath = dirname(path) || path
    return await openUrl(windowsPathToFileUrl(folderPath))
}

export async function copyTextToClipboard(text: string) {
    if (navigator.clipboard?.writeText) {
        await navigator.clipboard.writeText(text)
        return
    }

    const textarea = document.createElement("textarea")
    textarea.value = text
    textarea.setAttribute("readonly", "true")
    textarea.style.position = "fixed"
    textarea.style.opacity = "0"
    document.body.appendChild(textarea)
    textarea.select()

    try {
        document.execCommand("copy")
    } finally {
        textarea.remove()
    }
}
