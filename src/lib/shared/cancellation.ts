export const BATCH_CANCELLED_MESSAGE = "Batch operation cancelled"

export function createCancelledError() {
    return new Error(BATCH_CANCELLED_MESSAGE)
}

export function isCancelledError(error: unknown) {
    return (
        error instanceof Error &&
        (error.message === BATCH_CANCELLED_MESSAGE ||
            error.name === "AbortError")
    )
}

export function throwIfAborted(signal?: AbortSignal | null) {
    if (signal?.aborted) {
        throw createCancelledError()
    }
}

export async function raceWithAbort<T>(
    promise: Promise<T>,
    signal?: AbortSignal | null,
) {
    throwIfAborted(signal)

    if (!signal) {
        return await promise
    }

    return await new Promise<T>((resolve, reject) => {
        const handleAbort = () => {
            reject(createCancelledError())
        }

        signal.addEventListener("abort", handleAbort, { once: true })
        void promise
            .then(resolve)
            .catch(reject)
            .finally(() => {
                signal.removeEventListener("abort", handleAbort)
            })
    })
}
