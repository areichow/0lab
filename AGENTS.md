# ZeroAcid contributor instructions

These instructions apply to Imp and anyone planning, implementing, or reviewing work in this repository.


## Physical Zero testing and profiling

The project owner authorizes local project agents to use the physical Zero for in-scope testing and profiling. From the workstation on the same network, connect with `ssh rev@zero` on port 22 using the workstation's existing SSH credentials. Use `rev` by default. For installing a new .deb release or profiling operation that requires elevated privileges, the owner also provides `ssh root@zero`.

Before marking a device check pending, try this noninteractive probe:

```sh
ssh -o BatchMode=yes -o StrictHostKeyChecking=yes -o ConnectTimeout=5 rev@zero 'id -un && hostname && uname -m'
```

The verified response is `rev`, `zero`, `aarch64`. If the network sandbox requires approval, request it for the specific SSH operation. Report the actual connection error if the device is unavailable. Identify the build running on the device when reporting measurements, and check for another active test before starting a timed run.

If 0lab is already running on the Zero, the owner authorizes quitting or terminating 0lab as needed for deployment or testing without asking. Use a normal quit when practical.

The Legacy Light UI theme should never be used in tests - only the Default (dark) theme should be used for testing.

## UI Standards

- Allowing the user to move fast and efficiently is a high priority goal. If we are performing an action we can Undo safely, perform the action without a confirmation dialog.
- Confirmation Dialogs
Use CANCEL and DO IT consistently for confirmation dialogs. Esc always cancels and Enter/Return always executes the displayed action. Display the operation, target, scope, and consequential data loss. While a dialog owns input, its keys must not trigger underlying sequencer commands.
- As a rule, we should allow Undo/Redo with Ctrl-Z and Ctrl-Y at all times, including while transport is enabled
- If an action can be safely and reliably undone while transport is enaled, we do not need to prompt for confirmation
- When we have scrollable text views (like patch manager, files, etc) we should support PgUp/PgDown, Home/End and display a 1px wide vertical scrollbar that is scaled to represent how much data is off screen, and it should scroll as you move through the list. The scrollbar should be the color of the page's accent.
- Two-column ENG pages should respond to PgUp, PgDown, Home, and End. Home should take take you to the first parameter on the left column; End should take you to the last parameter on the right column; PgUp should take you to the first item in the current column; PgDown should take you to the last item in the current column.
- We are in the process of getting rid of the leading numbers on soft buttons. They're redundant and waste valuable text space! The leading numbers should remain in the help.

### State and data integrity

- Rendering and display snapshot construction must be read-only.
- Opening, inspecting, cancelling or failing an operation must not silently mutate project data.
- Destructive operations must disclose consequential losses before confirmation.
- Control bindings must not silently retarget when their original destination disappears.
- Preserve stable identities and event ownership across navigation, paging, replacement and history operations.
- Verify cancellation, confirmation, undo and persistence for destructive or structural changes.


### Real-time audio

- Preserve the established real-time rendering constraints.
- Do not introduce blocking I/O, unbounded work or avoidable allocations into audio callbacks.
- Evaluate audible and timing regressions against matched workloads and builds.
- Distinguish startup and intentional stream transitions from steady-state playback interruptions.
- Profile before optimizing.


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


## Hardware test fixtures

When owner acceptance requires test fixtures, Imp must generate and stage all required project files, WAV files and supporting assets before handing off the work package.

- Use `.local/owner-tests/wp-<ID>/` on the workstation and `/home/rev/owner-tests/wp-<ID>/` on the physical Zero.
- Include all fixtures required by the documented acceptance procedure, including any necessary independent copies for destructive tests.
- Ensure fixtures are compatible with the delivered package revision.
- Transfer fixtures to the Zero when available and verify successful transfer.
- Preserve reproducible fixture generation commands or scripts in the repository.
- Record the fixture directory and required files in the canonical implementation plan.
- Do not overwrite the owner's existing projects or previously staged fixtures without authorization.

The owner should be able to begin hardware acceptance immediately without manually constructing, generating or transferring test fixtures.


## Canonical documentation

- Update `README.md` in the same change when major user-facing features, navigation, setup, or project status change. Refresh affected screenshots with `tools/generate-screenshots.py` and keep README links aligned with the canonical HTML guides.
- `docs/v2-implementation-plan.md` is the authoritative source for implementation scope, work-package sequencing, owner decisions, findings, acceptance criteria and progress.
- AGENTS.md defines standing contributor procedures.
- The canonical navigation map and screen layouts define the intended UI and physical control behavior.
- The canonical navigation map and screen layout should be updated to reflect changes made to UI and behavior.
- Update existing documents in place. Do not create separate plans, handoff documents, status reports or competing specifications without owner approval.
- Resolve discrepancies between specifications explicitly. Do not silently reinterpret requirements or change established design decisions.
- Maintain one authoritative current implementation and acceptance status table in the canonical implementation plan.
- Update status entries in place rather than appending superseding status reports.
- Retain reusable specifications, acceptance procedures, architectural decisions, current build identity and unresolved findings.
- Consolidate resolved findings and superseded verification records. Use Git history for historical implementation and test evidence.
- Do not duplicate detailed test logs or chat handoffs in the implementation plan.
- Update `config/0lab.conf` whenever a supported setting or its default changes. List all options the current application uses, remove entries it no longer uses, and show each option at its actual default with the assignment commented out.
- When a feature, screen, or UI element introduces a semantic color choice, add a configurable role and document its default and purpose in both the commented Default (dark) example in `config/0lab.conf` and `docs/THEMING.md`. 

## Roles and authority

Perform only the assigned role.

- **Owner:** Approves consequential design decisions, scope changes, hardware acceptance and exceptions to progression gates. The Owner's word is law - if you cannot execute the Owner's directives, explain why and get further direction.
- **Planner:** Define scope, architecture, dependencies, work packages and acceptance criteria. Do not implement production code or tests unless explicitly authorized.
- **Imp:** Implement assigned work, investigate defects, maintain regression coverage and execute verification. Do not independently expand scope or revise architectural requirements.
- **Reviewer:** Independently evaluate implementation and evidence against documented requirements. Record findings and disposition. Do not implement corrections.

Changing roles requires explicit owner direction.


## Work-package execution

- Start from the assigned work-package or checkpoint ID in the canonical implementation plan.
- Treat previous accepted functionality and architectural decisions as constraints.
- Complete independent work without unnecessary owner intervention. Escalate only consequential ambiguity, architectural conflicts or genuine blockers.
- Record newly discovered out-of-scope defects in their owning packages rather than implementing unrelated corrections.
- Stop at the assigned acceptance boundary. Do not advance to another package without authorization.


## Work-package packaging and deployment

At the completion of each implementation work package, including corrective implementation assignments, Imp must:

- Increment the patch ("point-point") semantic version (e.g., `0.3.1` → `0.3.2`) on every code change using `./tools/bump-version.sh patch` (which updates `CMakeLists.txt`, `app-builder.json`, `src/view/screens/splash_canvas.h`, and `README.md` together). Keep `APP_DEBIAN_REVISION` empty so Debian packages carry a clean semantic version (`0lab_<version>_arm64.deb`) as required by the CardputerZero store (`czdev bump`).
- Build a fresh ARM64 Debian package using the existing `cp0-cross-package` workflow and documented build procedures.
- Verify package metadata, architecture, contents and executable identity.
- Install the package on the physical Zero if available. Preserve existing user data and configuration. Follow the physical Zero testing instructions above if 0lab is already running.
- Verify the installed package revision and executable hash.
- Record the source commit, package revision, artifact path, SHA-256 hashes and installation status in the canonical implementation plan.

Preserve previous package artifacts for regression testing and rollback.

Increment the patch version on every code change and never reuse a previously delivered version for changed application code (documentation-only reviews need no version bump). Use `./tools/release.sh [patch|minor|major|<X.Y.Z>]` to bump the version, build a new `.deb`, publish to GitHub via `tools/publish.sh`, and submit `czdev bump --deb dist/0lab_<version>_arm64.deb`.

If the Zero is unavailable or another active test prevents deployment, complete the package build and record installation as pending. Do not omit packaging because physical hardware testing is deferred.

Package installation constitutes deployment of a test candidate, not owner acceptance.


## Planning and investigation discipline

Perform only the investigation necessary for the assigned role and objective.

- Distinguish defect triage from implementation-level diagnosis.
- Do not duplicate investigations already documented in the repository.
- Delegate implementation-level diagnosis to Imp unless an architectural decision is required.
- Prefer targeted source inspection over repository-wide exploration.
- Avoid speculative refactoring and optimization without demonstrated need.
- When sufficient evidence exists to complete the assignment, update the canonical documentation and stop.
- If an investigation becomes substantially broader than its original assignment, record the blocker and seek direction rather than continuing indefinitely.

Optimize for accepted project progress per unit of reasoning and usage, not the comprehensiveness of the investigation.


## Verification and independent review

Verify observable behavior against the documented acceptance criteria. A successful build or test exit alone does not establish functional correctness.

Run automated UI tests and owner visual checks once using the built-in Default theme. For tests of theme configuration itself, derive fixtures from Default and vary only the settings needed to exercise that behavior.

For defects, reproduce the failure where practical, correct its root cause and add targeted regression coverage. Do not weaken existing assertions to obtain passing results.

Distinguish three verification scopes:

- **Initial checkpoint:** Review the covered implementation and applicable architectural contracts.
- **Corrective re-review:** Review outstanding findings, corrective diffs, affected contracts and relevant regression tests.
- **Integrated phase acceptance:** Verify cumulative behavior and cross-subsystem interactions.

Retain previously verified findings unless subsequent changes invalidate their supporting evidence. Do not repeat successful investigations or verification procedures without a concrete reason or a documented gate requiring them.

Classify findings as blocking defects, non-blocking defects or optional improvements. Document the owning package, evidence and acceptance requirements for blocking findings.

Independent reviewers may be any owner-designated agent.


## Acceptance and hardware deferral

Distinguish implementation completion, automated verification, independent review, physical hardware verification and owner acceptance.

Do not represent unperformed verification as passed.

An explicit owner deferral permits progression only within the scope of the recorded exception. Preserve outstanding physical verification requirements for subsequent acceptance.

Do not reopen resolved findings unless new evidence or corrective changes invalidate them.


## Handoffs

All assignments inherit AGENTS.md. Prompts should identify the assigned role, work package or checkpoint, and any owner-authorized exceptions.

Record substantive findings, decisions, implementation status and verification evidence in the existing canonical implementation plan.

Keep chat handoffs concise: disposition, commit hashes, verification status, outstanding blockers and next eligible assignment.

Commit repository changes according to the standing commit procedures above. Chat-only assignments require no commit.
