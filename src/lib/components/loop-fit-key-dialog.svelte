<script lang="ts">
    import * as Dialog from "$lib/components/ui/dialog"
    import Button from "$lib/components/ui/button/button.svelte"
    import Label from "$lib/components/ui/label/label.svelte"
    import KeySelect from "$lib/components/key-select.svelte"
    import {
        confirmLoopFitKeyPrompt,
        loopFitKeyDialog,
        skipLoopFitKeyPrompt,
    } from "$lib/shared/loop-fit.svelte"

    $effect(() => {
        if (!loopFitKeyDialog.open && loopFitKeyDialog.resolve) {
            skipLoopFitKeyPrompt()
        }
    })
</script>

<Dialog.Root bind:open={loopFitKeyDialog.open}>
    <Dialog.Content class="sm:max-w-[460px]">
        <Dialog.Header>
            <Dialog.Title>Choose Project Key (optional)</Dialog.Title>
            <Dialog.Description>
                Splicerr could not confidently detect the project key from MIDI
                notes. Pick a key to transpose the loop, or skip to match the
                project tempo only. The choice is remembered for this project.
            </Dialog.Description>
        </Dialog.Header>

        <div class="flex flex-col gap-4 py-4">
            <div class="flex flex-col gap-2 text-sm">
                <div>
                    <span class="text-muted-foreground">Detection source:</span>
                    {loopFitKeyDialog.source || "none"}
                </div>
                <div>
                    <span class="text-muted-foreground">Detected key:</span>
                    {loopFitKeyDialog.pendingProjectKey}
                </div>
            </div>

            <div class="flex flex-col gap-2">
                <Label for="loopFitKey">Target key</Label>
                <KeySelect
                    bind:key={loopFitKeyDialog.selectedKey}
                    bind:chord_type={loopFitKeyDialog.selectedChordType}
                    onselect={() => {
                        loopFitKeyDialog.error = ""
                    }}
                />
            </div>

            {#if loopFitKeyDialog.error}
                <p class="text-sm text-destructive">
                    {loopFitKeyDialog.error}
                </p>
            {/if}

            <p class="text-xs text-muted-foreground">
                Prefer never being asked? Set Loop Fit key matching to
                "Auto" or "Tempo only" in Settings.
            </p>
        </div>

        <Dialog.Footer class="gap-2">
            <Button variant="outline" onclick={skipLoopFitKeyPrompt}>
                Skip (tempo only)
            </Button>
            <Button onclick={confirmLoopFitKeyPrompt}>Transpose to key</Button>
        </Dialog.Footer>
    </Dialog.Content>
</Dialog.Root>
