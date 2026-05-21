import { appConfigDir } from "@tauri-apps/api/path"
import {
    BaseDirectory,
    exists,
    mkdir,
    readTextFile,
    writeTextFile,
} from "@tauri-apps/plugin-fs"
import {
    createPersistentImportQueueDocument,
    parsePersistentImportQueueText,
    type PersistentImportQueueEntry,
} from "./import-queue-persistence-logic"

const IMPORT_QUEUE_FILE_NAME = "import-queue.json"

async function ensureAppConfigDirectoryExists() {
    const appConfig = await appConfigDir()
    if (!(await exists(appConfig))) {
        await mkdir(appConfig)
    }
}

export async function loadPersistentImportQueue() {
    if (
        !(await exists(IMPORT_QUEUE_FILE_NAME, {
            baseDir: BaseDirectory.AppConfig,
        }))
    ) {
        return []
    }

    const fileContent = await readTextFile(IMPORT_QUEUE_FILE_NAME, {
        baseDir: BaseDirectory.AppConfig,
    })

    return parsePersistentImportQueueText(fileContent)
}

export async function savePersistentImportQueue(
    entries: PersistentImportQueueEntry[],
) {
    await ensureAppConfigDirectoryExists()
    await writeTextFile(
        IMPORT_QUEUE_FILE_NAME,
        JSON.stringify(createPersistentImportQueueDocument(entries), null, 2),
        {
            baseDir: BaseDirectory.AppConfig,
        },
    )
}
