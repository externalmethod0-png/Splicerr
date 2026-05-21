<script lang="ts">
    import CheckCircle2 from "lucide-svelte/icons/check-circle-2"
    import ChevronDown from "lucide-svelte/icons/chevron-down"
    import Clipboard from "lucide-svelte/icons/clipboard"
    import FolderOpen from "lucide-svelte/icons/folder-open"
    import LoaderCircle from "lucide-svelte/icons/loader-circle"
    import RotateCcw from "lucide-svelte/icons/rotate-ccw"
    import Trash2 from "lucide-svelte/icons/trash-2"
    import TriangleAlert from "lucide-svelte/icons/triangle-alert"
    import X from "lucide-svelte/icons/x"
    import CircleSlash from "lucide-svelte/icons/circle-slash"
    import Button from "$lib/components/ui/button/button.svelte"
    import {
        clearFinishedJobs,
        jobCenter,
        requestJobCancellation,
        type JobCenterJob,
        type JobCenterOperation,
        type JobCenterStatus,
    } from "$lib/shared/job-center.svelte"
    import {
        copyTextToClipboard,
        openFolderForPath,
    } from "$lib/shared/path-actions"
    import { cn } from "$lib/utils"

    let actionError = $state("")
    let copiedJobId = $state<string | null>(null)

    const activeJobCount = $derived(
        jobCenter.jobs.filter(
            (job) => job.status === "queued" || job.status === "running",
        ).length,
    )
    const finishedJobCount = $derived(
        jobCenter.jobs.length - activeJobCount,
    )

    const operationLabel = (operation: JobCenterOperation) => {
        switch (operation) {
            case "cache":
                return "Cache"
            case "download":
                return "Download"
            case "import":
                return "Import"
            case "insert":
                return "Insert"
        }
    }

    const statusLabel = (status: JobCenterStatus) => {
        switch (status) {
            case "cancelled":
                return "Cancelled"
            case "completed":
                return "Done"
            case "failed":
                return "Failed"
            case "queued":
                return "Queued"
            case "running":
                return "Running"
        }
    }

    const progressPercent = (job: JobCenterJob) => {
        if (job.status === "completed") {
            return 100
        }

        if (job.total <= 0) {
            return job.status === "running" ? 12 : 0
        }

        return Math.min(
            100,
            Math.max(0, Math.round((job.current / job.total) * 100)),
        )
    }

    const statusClass = (status: JobCenterStatus) =>
        cn(
            "rounded-md border px-1.5 py-0.5 text-[11px] font-medium",
            status === "completed" &&
                "border-emerald-500/30 bg-emerald-500/10 text-emerald-400",
            status === "failed" &&
                "border-destructive/40 bg-destructive/10 text-warn",
            status === "cancelled" &&
                "border-muted-foreground/30 bg-muted text-muted-foreground",
            (status === "queued" || status === "running") &&
                "border-primary/30 bg-primary/10 text-primary",
        )

    const copyJobPaths = async (job: JobCenterJob) => {
        if (job.paths.length === 0) {
            return
        }

        actionError = ""
        try {
            await copyTextToClipboard(job.paths.join("\n"))
            copiedJobId = job.id
            window.setTimeout(() => {
                if (copiedJobId === job.id) {
                    copiedJobId = null
                }
            }, 1200)
        } catch (error) {
            actionError =
                error instanceof Error ? error.message : String(error)
        }
    }

    const openJobFolder = async (job: JobCenterJob) => {
        if (job.paths.length === 0) {
            return
        }

        actionError = ""
        try {
            await openFolderForPath(job.paths[0])
        } catch (error) {
            actionError =
                error instanceof Error ? error.message : String(error)
        }
    }
</script>

<section class="flex flex-col gap-3 rounded-lg border p-3">
    <div class="flex flex-wrap items-center justify-between gap-3">
        <div class="min-w-0">
            <div class="flex items-center gap-2">
                <div class="text-sm font-medium">Job Center</div>
                {#if activeJobCount > 0}
                    <span class="text-xs text-muted-foreground">
                        {activeJobCount} active
                    </span>
                {/if}
                {#if finishedJobCount > 0}
                    <span class="text-xs text-muted-foreground">
                        {finishedJobCount} finished
                    </span>
                {/if}
            </div>
            {#if actionError}
                <p class="mt-1 text-xs text-warn">{actionError}</p>
            {/if}
        </div>
        <div class="flex items-center gap-2">
            {#if finishedJobCount > 0}
                <Button
                    variant="outline"
                    size="icon"
                    title="Clear finished jobs"
                    aria-label="Clear finished jobs"
                    onclick={clearFinishedJobs}
                >
                    <Trash2 />
                </Button>
            {/if}
            <Button
                variant="outline"
                size="icon"
                title={jobCenter.expanded ? "Collapse jobs" : "Expand jobs"}
                aria-label={jobCenter.expanded ? "Collapse jobs" : "Expand jobs"}
                onclick={() => {
                    jobCenter.expanded = !jobCenter.expanded
                }}
            >
                <ChevronDown
                    class={cn(
                        "transition-transform",
                        jobCenter.expanded ? "rotate-180" : "",
                    )}
                />
            </Button>
        </div>
    </div>

    {#if jobCenter.expanded}
        {#if jobCenter.jobs.length === 0}
            <p class="text-xs text-muted-foreground">No jobs yet.</p>
        {:else}
            <div class="flex max-h-72 flex-col gap-2 overflow-y-auto pr-1">
                {#each jobCenter.jobs as job (job.id)}
                    <div class="rounded-md border p-3">
                        <div class="flex flex-wrap items-start justify-between gap-3">
                            <div class="min-w-0 flex-1">
                                <div class="flex flex-wrap items-center gap-2">
                                    {#if job.status === "running"}
                                        <LoaderCircle class="size-4 animate-spin text-primary" />
                                    {:else if job.status === "completed"}
                                        <CheckCircle2 class="size-4 text-emerald-400" />
                                    {:else if job.status === "failed"}
                                        <TriangleAlert class="size-4 text-warn" />
                                    {:else if job.status === "cancelled"}
                                        <CircleSlash class="size-4 text-muted-foreground" />
                                    {:else}
                                        <LoaderCircle class="size-4 text-muted-foreground" />
                                    {/if}
                                    <span class="truncate text-sm font-medium">
                                        {job.title}
                                    </span>
                                    <span class={statusClass(job.status)}>
                                        {statusLabel(job.status)}
                                    </span>
                                    <span class="text-xs text-muted-foreground">
                                        {operationLabel(job.operation)}
                                    </span>
                                </div>
                                {#if job.detail}
                                    <p class="mt-1 truncate text-xs text-muted-foreground">
                                        {job.detail}
                                    </p>
                                {/if}
                                {#if job.error}
                                    <p class="mt-1 text-xs text-warn">
                                        {job.error}
                                    </p>
                                {/if}
                                <div class="mt-2 flex items-center gap-2">
                                    <div class="h-1.5 min-w-24 flex-1 rounded-full bg-muted">
                                        <div
                                            class={cn(
                                                "h-full rounded-full transition-all",
                                                job.status === "failed"
                                                    ? "bg-warn"
                                                    : job.status === "cancelled"
                                                      ? "bg-muted-foreground"
                                                      : "bg-primary",
                                            )}
                                            style={`width: ${progressPercent(job)}%`}
                                        ></div>
                                    </div>
                                    <span class="w-16 text-right text-xs text-muted-foreground">
                                        {job.total > 0
                                            ? `${Math.min(job.current, job.total)}/${job.total}`
                                            : "--"}
                                    </span>
                                </div>
                                {#if job.paths.length > 0 || job.skippedCount > 0 || job.failedCount > 0}
                                    <p class="mt-2 text-xs text-muted-foreground">
                                        {job.paths.length} path{job.paths.length === 1 ? "" : "s"}
                                        {#if job.skippedCount > 0}
                                            | {job.skippedCount} skipped
                                        {/if}
                                        {#if job.failedCount > 0}
                                            | {job.failedCount} failed
                                        {/if}
                                    </p>
                                {/if}
                            </div>
                            <div class="flex shrink-0 flex-wrap justify-end gap-2">
                                {#if job.status === "running" || job.status === "queued"}
                                    <Button
                                        variant="destructive"
                                        size="icon"
                                        title="Cancel job"
                                        aria-label="Cancel job"
                                        disabled={!job.cancel}
                                        onclick={() => requestJobCancellation(job.id)}
                                    >
                                        <X />
                                    </Button>
                                {/if}
                                <Button
                                    variant="outline"
                                    size="icon"
                                    title="Retry job"
                                    aria-label="Retry job"
                                    disabled={!job.retry || job.status === "running"}
                                    onclick={() => job.retry?.()}
                                >
                                    <RotateCcw />
                                </Button>
                                <Button
                                    variant="outline"
                                    size="icon"
                                    title="Open folder"
                                    aria-label="Open folder"
                                    disabled={job.paths.length === 0}
                                    onclick={() => {
                                        void openJobFolder(job)
                                    }}
                                >
                                    <FolderOpen />
                                </Button>
                                <Button
                                    variant="outline"
                                    size="icon"
                                    title="Copy path"
                                    aria-label="Copy path"
                                    disabled={job.paths.length === 0}
                                    onclick={() => {
                                        void copyJobPaths(job)
                                    }}
                                >
                                    <Clipboard />
                                </Button>
                                {#if copiedJobId === job.id}
                                    <span class="self-center text-xs text-muted-foreground">
                                        Copied
                                    </span>
                                {/if}
                            </div>
                        </div>
                    </div>
                {/each}
            </div>
        {/if}
    {/if}
</section>
