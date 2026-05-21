export type JobCenterOperation = "cache" | "download" | "import" | "insert"
export type JobCenterStatus =
    | "cancelled"
    | "completed"
    | "failed"
    | "queued"
    | "running"

export interface JobCenterJob {
    cancel?: () => void
    createdAt: number
    current: number
    detail: string
    error: string
    failedCount: number
    finishedAt: number | null
    id: string
    operation: JobCenterOperation
    paths: string[]
    retry?: () => void
    skippedCount: number
    status: JobCenterStatus
    title: string
    total: number
    updatedAt: number
}

type CreateJobOptions = {
    cancel?: () => void
    current?: number
    detail?: string
    operation: JobCenterOperation
    retry?: () => void
    status?: JobCenterStatus
    title: string
    total?: number
}

type JobPatch = Partial<
    Omit<JobCenterJob, "createdAt" | "id" | "updatedAt">
>

const MAX_JOB_HISTORY = 25

export const jobCenter = $state({
    expanded: true,
    jobs: [] as JobCenterJob[],
})

function createJobId() {
    return `${Date.now()}-${Math.random().toString(36).slice(2, 8)}`
}

function findJob(id: string) {
    return jobCenter.jobs.find((job) => job.id === id)
}

function isTerminalStatus(status: JobCenterStatus) {
    return (
        status === "cancelled" ||
        status === "completed" ||
        status === "failed"
    )
}

export function createJob(options: CreateJobOptions) {
    const now = Date.now()
    const job: JobCenterJob = {
        cancel: options.cancel,
        createdAt: now,
        current: options.current ?? 0,
        detail: options.detail ?? "",
        error: "",
        failedCount: 0,
        finishedAt: null,
        id: createJobId(),
        operation: options.operation,
        paths: [],
        retry: options.retry,
        skippedCount: 0,
        status: options.status ?? "running",
        title: options.title,
        total: options.total ?? 0,
        updatedAt: now,
    }

    jobCenter.expanded = true
    jobCenter.jobs = [job, ...jobCenter.jobs].slice(0, MAX_JOB_HISTORY)
    return job.id
}

export function updateJob(id: string, patch: JobPatch) {
    const job = findJob(id)
    if (!job) {
        return
    }

    Object.assign(job, patch, { updatedAt: Date.now() })
}

export function completeJob(id: string, patch: JobPatch = {}) {
    updateJob(id, {
        ...patch,
        cancel: undefined,
        error: "",
        finishedAt: Date.now(),
        status: "completed",
    })
}

export function failJob(id: string, error: string, patch: JobPatch = {}) {
    updateJob(id, {
        ...patch,
        cancel: undefined,
        error,
        finishedAt: Date.now(),
        status: "failed",
    })
}

export function cancelJob(id: string, patch: JobPatch = {}) {
    updateJob(id, {
        ...patch,
        cancel: undefined,
        error: "",
        finishedAt: Date.now(),
        status: "cancelled",
    })
}

export function requestJobCancellation(id: string) {
    const job = findJob(id)
    if (!job || isTerminalStatus(job.status)) {
        return
    }

    const cancel = job.cancel
    updateJob(id, {
        detail: "Cancelling...",
    })
    cancel?.()
}

export function clearFinishedJobs() {
    jobCenter.jobs = jobCenter.jobs.filter(
        (job) => !isTerminalStatus(job.status),
    )
}

export function createFailedJob(options: {
    detail?: string
    error: string
    operation: JobCenterOperation
    retry?: () => void
    title: string
}) {
    const id = createJob({
        detail: options.detail ?? "",
        operation: options.operation,
        retry: options.retry,
        title: options.title,
    })
    failJob(id, options.error)
    return id
}
