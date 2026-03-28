<script lang="ts">
    import "../app.css"
    import { ModeWatcher } from "mode-watcher"
    import LoopFitKeyDialog from "$lib/components/loop-fit-key-dialog.svelte"

    let { children } = $props()
</script>

<ModeWatcher />
<LoopFitKeyDialog />
{@render children?.()}
