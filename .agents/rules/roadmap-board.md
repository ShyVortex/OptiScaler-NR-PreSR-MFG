# Roadmap Board (GitHub Projects)

The roadmap is the GitHub Projects board **"OptiScaler NR-PreSR-MFG Roadmap"**: <https://github.com/users/ShyVortex/projects/2>. It is the only roadmap tracker; do not create roadmap issues or pinned lists. Board changes (adding, moving and removing items, notes) are made without asking and reported in the reply. Comments, closing issues and merges still need the user's approval, as elsewhere.

## IDs

| What | ID |
|---|---|
| Project (owner `ShyVortex`, number 2) | `PVT_kwHOBqH1Ys4BwjnC` |
| Status field | `PVTSSF_lAHOBqH1Ys4BwjnCzhufYe8` |
| Status: Todo / In Progress / In Review / Testing / Done | `f75ad846` / `47fc9ee4` / `eb80cb1f` / `949fd59d` / `98236657` |
| Term field | `PVTSSF_lAHOBqH1Ys4BwjnCzhufYiU` |
| Term: Short term / Medium term / Long term | `7168c363` / `ad471a8b` / `468f2e35` |

The `gh` token needs the `project` scope (`gh auth refresh -s project`). Typical calls:

```bash
gh project item-add 2 --owner ShyVortex --url <issue-or-pr-url> --format json --jq .id
gh project item-edit --project-id PVT_kwHOBqH1Ys4BwjnC --id <item-id> \
  --field-id <field-id> --single-select-option-id <option-id>
gh project item-list 2 --owner ShyVortex --format json
gh project item-delete 2 --owner ShyVortex --id <item-id>
```

Changing the Status or Term options must go through `updateProjectV2Field` with every existing option's `id`; options sent without their `id` are recreated and every item loses its value.

## Issues

1. **Confirmed OptiScaler defect** (the validity assessment of `workflow-planning.md` §4 passed): add the original GitHub issue, in whichever repo it was opened (`ShyVortex/OptiScaler-NR-PreSR-MFG` or `ShyVortex/DLSS-Unlocked`), never a draft copy. Status **Todo**; Term **Short term** for bugs, **Medium term** for features, unless the user picks another.
2. **Not an OptiScaler defect** (misconfiguration, the RTX 20/30 mod, Proton / Wine, the game, the driver): never added. The `docs/issues/` document is still written.
3. **Plan approved and Task 1 started**: **In Progress**.
4. **Implemented, test build handed to the user or reporter**: **Testing**.
5. **Done** only when both hold: the user (or the reporter) confirmed it in game, and it is merged to `main`. The same gate as `workflow-planning.md` §8; a merge or passing unit tests alone never count.
6. **Partly fixed** (for example Windows confirmed, Linux open): stays where it is with a note naming what is open, or the open part becomes a new item.
7. **Draft items**: when work on one starts, convert it to an issue in this repo (`convertProjectV2DraftIssueItemToIssue`), so a PR can close it.
8. Record the board item ID in the implementation plan file and in the related memory note, so a later session can move the item without searching the board.

## Pull requests

### Our own

- The PR description links the item: `Fixes ShyVortex/OptiScaler-NR-PreSR-MFG#N` for an issue in this repo, `Related: ShyVortex/DLSS-Unlocked#N` for one in DLSS Unlocked (GitHub does not close it across repos: move that item by hand).
- The PR is not added as a separate item: the issue is the item, the PR shows linked under it.
- Our PRs are opened after the in-game confirmation, so the merge moves the item to **Done** (by the "Item closed" workflow for this repo's issues, by hand otherwise).

### Contributors'

| Moment | Board |
|---|---|
| Review starts | Add the PR, Status **In Review**, Term by scope. If it fixes an item already on the board, link it there instead of adding a second item. |
| Changes requested | Stays **In Review**, with a note naming the open requests. |
| Approved, test build running | **Testing** |
| Merged and the user's regression run is done | **Done** |
| Merged, testing continues after the merge (for example parity runs) | Stays **Testing** until those runs are done. |
| Closed without merging | Removed from the board (`gh project item-delete`). |

## GitHub's built-in workflows

Set on the board (⋯ → Workflows), not through the API:

- **Item closed → Done**: issues only. For pull requests it would mark a contributor PR closed without merging as Done.
- **Pull request merged → Done**: off. A merged contributor PR can still be in Testing.
- **Auto-add to project**: optional; one is available on the free plan and covers one repository only, so items from DLSS Unlocked are always added by hand.
