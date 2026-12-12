# ZeroAcid contributor instructions

These instructions apply to Imp and anyone planning, implementing, or reviewing work in this repository.

## Physical Zero testing and profiling

The project owner authorizes local project agents to use the physical Zero for in-scope testing and profiling. From the workstation on the same network, connect with `ssh rev@zero` on port 22 using the workstation's existing SSH credentials. Use `rev` by default. For installing a new .deb release or profiling operation that requires elevated privileges, the owner also provides `ssh root@zero`.

Before marking a device check pending, try this noninteractive probe:

```sh
ssh -o BatchMode=yes -o StrictHostKeyChecking=yes -o ConnectTimeout=5 rev@zero 'id -un && hostname && uname -m'
```

The verified response is `rev`, `zero`, `aarch64`. If the network sandbox requires approval, request it for the specific SSH operation. Report the actual connection error if the device is unavailable. Identify the build running on the device when reporting measurements, and check for another active test before starting a timed run.

## UI Standards
- Confirmation Dialogs
Use CANCEL and DO IT consistently for confirmation dialogs. Esc always cancels and Enter/Return always executes the displayed action.

Display the operation, target, scope, and consequential data loss. While a dialog owns input, its keys must not trigger underlying sequencer commands.


## Commit each completed change

- Begin with `git status --short --branch`. Preserve existing work, including untracked files. When a file contains unrelated edits, otage only your changes with `git add -p -- <path>`.
- For every implementation or documentation task, commit each coherent, verified change as you finish it. Include the tests, documentation, and build updates that belong to that change. Split independently reviewable changes into separate commits.
- Stage files by explicit path. Review the staged diff and its file list before committing. Keep local reference checkouts, session transcripts, and unrelated files out of the commit.

```sh
git add -- <changed-path> [<another-changed-path> ...]
git diff --cached --check
git diff --cached
git ci -m "<brief description of the change>"
```

`git ci` is the project's preferred spelling for `git commit`. If a fresh checkout lacks that alias, use `git -c alias.ci=commit ci -m "<brief description of the change>"`.

- Check `git status --short --branch` after committing. In the handoff, give the commit hashes and subjects, checks run, and any verification still requiring a physical Zero. If a commit fails, resolve the failure or report the specific blocker.
- Keep commits local unless the user requests a push or publication.

## Planning and review handoffs

Every implementation or fix prompt for Imp or a future worker must explicitly say to verify each coherent change, stage its changed paths with `git add --`, commit it with `git ci -m "<brief change comment>"`, and report the commit hashes. Include this instruction even when the recipient has access to this file.

Planning and review tasks that produce only a chat response require no commit. When the user requests a repository artifact, commit the artifact.

### Reasoning and investigation discipline

Perform only the investigation necessary for the assigned role and objective.

- Planning and triage do not require exhaustive root-cause analysis of every defect.
- Do not duplicate investigations already documented in the repository.
- Delegate implementation-level diagnosis to Imp unless an architectural decision is required.
- Prefer targeted source inspection over repository-wide exploration.
- Do not repeat successful verification procedures without a concrete reason.
- When sufficient evidence exists to complete the assignment, update the canonical documentation and stop.

Optimize for accepted project progress per unit of reasoning and usage, not the comprehensiveness of the investigation.