#!/usr/bin/env python3
"""Folder-size budgets and budget-driven pruning for ignored trees.

YOHAKU keeps generated output under gitignored roots (artifacts/, build/);
git cannot restore them, so deletion must be deliberate:
  - `check` FAILs when a budgeted area exceeds its cap (session-start gate).
  - `prune-artifacts` / `prune-build` delete oldest unpinned top-level
    entries until the area is back under budget. Dry-run by default;
    --apply writes a manifest (file list + SHA-256 of exe/dll/pak/utoc/ucas
    where present) under build/retention-manifests/ before deleting.
  - `inventory` prints the full size/class report as JSON.

Division of labour with tools/cleanup-generated.ps1: the PowerShell tool
owns *generation* retention (newest copy per family in artifacts/ and
build/, native-scratch runs, opt-in UE cache). This tool owns *budgets*;
its prunes skip the PowerShell-owned families and the pinned entries
below, and act as the hard backstop when a tree still exceeds its cap.

Pins are exact top-level names (case-insensitive), never substrings:
  artifacts/user-products          user product data, never deleted
  artifacts/*.json (top level)     release receipts / source records
  build/windows                    current release, never deleted
  build/retention-manifests        prune manifests (this tool's records)
  build/.yohaku-release.lock       promotion lock file
local-models/ and local-runtime/ are never deletion targets: inventory
records them and `check` warns on abnormal growth only.

Classification rules: docs/retention.md. Standard library only, so any
CPython 3 can run it (`py -3 -I tools/clean_yohaku.py ...`).
"""

import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import stat
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent

GiB = 1024 ** 3

# Hard budgets: `check` FAILs above these. See docs/retention.md.
ARTIFACTS_BUDGET_BYTES = 2 * GiB
# build/ budget applies to the managed part only (build/ minus the pinned
# build/windows release, which is reported separately and never pruned).
BUILD_BUDGET_BYTES = 2 * GiB

# Warn-only thresholds. local-models/local-runtime are never deleted;
# exceeding a warn level means "model/runtime provisioning grew, look at
# it", not "delete something". Baselines measured 2026-12-21:
# local-models 6.70 GiB (essentially the Gemma 4 12B weights),
# local-runtime 1.59 GiB, .git 0.87 GiB.
LOCAL_MODELS_WARN_BYTES = 10 * GiB
LOCAL_RUNTIME_WARN_BYTES = 3 * GiB
GIT_WARN_BYTES = 2 * GiB
UE_CACHE_WARN_BYTES = 15 * GiB

DEFAULT_GRACE_HOURS = 6.0  # entries touched more recently than this are in-flight work
TINY_BYTES = 10 * 1024 * 1024  # top-level entries smaller than this are never auto-pruned

PINNED_BUILD_TOPS = {"windows", "retention-manifests", ".yohaku-release.lock"}
PINNED_ARTIFACTS_TOPS = {"user-products"}

MANIFEST_EXTS = {".exe", ".dll", ".pak", ".utoc", ".ucas"}


class RetentionError(RuntimeError):
    """Pruning must stop (e.g. a release promotion holds the lock)."""


def is_link(path: Path) -> bool:
    """True for symlinks AND Windows junctions.

    os.path.islink()/Path.is_symlink() do not report junctions on CPython
    3.14 (verified 2026-12-21), so junctions must be checked explicitly:
    walking or recursively deleting through one would touch its target.
    """
    path = Path(path)
    if os.path.islink(path):
        return True
    is_junction = getattr(path, "is_junction", None)
    return bool(is_junction()) if is_junction is not None else False


def measure(path: Path) -> tuple[int, float]:
    """(size_bytes, latest_mtime) without descending into links."""
    path = Path(path)
    if not path.exists() and not is_link(path):
        return 0, 0.0
    if not path.is_dir() or is_link(path):
        try:
            st = path.lstat()
            return st.st_size, st.st_mtime
        except OSError:
            return 0, 0.0
    total = 0
    latest = 0.0
    for root, dirs, files in os.walk(path, followlinks=False):
        # Do not descend into junctions/symlinked dirs.
        dirs[:] = [d for d in dirs if not is_link(Path(root) / d)]
        for name in files:
            try:
                st = os.stat(os.path.join(root, name))
            except OSError:
                continue
            total += st.st_size
            latest = max(latest, st.st_mtime)
    return total, latest


def area_size(root: Path, rel: str) -> tuple[int, float]:
    return measure(Path(root) / rel)


def build_windows_size(root: Path) -> int:
    return measure(Path(root) / "build" / "windows")[0]


def managed_build_size(root: Path) -> tuple[int, float]:
    """build/ total minus the pinned build/windows release."""
    total, latest = area_size(root, "build")
    managed = total - build_windows_size(root)
    return max(managed, 0), latest


# --- Top-level classification -------------------------------------------------
# Exact-name pins first (case-insensitive). Substring pins are banned here:
# a bare substring once silently kept every dist dir in the Racing repo.

_RE_NATIVE_VALIDATION = re.compile(r"^native-validation-[0-9a-f]{32}$")
_RE_PENDING_VERIFY = re.compile(r"^[a-z0-9-]+-pending-verify$")


def artifacts_top_class(path: Path) -> str:
    name = path.name
    if name.casefold() in PINNED_ARTIFACTS_TOPS:
        return "KEEP-PINNED"
    if path.is_file() and path.suffix.casefold() == ".json":
        # Release receipts and source records at artifacts/ top level.
        return "KEEP-PINNED"
    if path.is_dir():
        if _RE_NATIVE_VALIDATION.match(name) or _RE_PENDING_VERIFY.match(name):
            return "PS1-OWNED"  # generation families of cleanup-generated.ps1
    return "CANDIDATE"


def build_top_class(path: Path) -> str:
    name = path.name
    if name.casefold() in PINNED_BUILD_TOPS:
        return "KEEP-PINNED"
    base = name[:-7] if name.casefold().endswith("-symbols") else name
    if (
        name in ("native-validation", "native-scratch")
        or "_before_" in name
        or "-release-pending-" in base
        or "-release-failed-" in base
        or base.endswith("-pending")
        or base.endswith("-validation")
        or name.endswith("-symbols")
    ):
        return "PS1-OWNED"  # generation families of cleanup-generated.ps1
    return "CANDIDATE"


TOP_CLASSIFIERS = {"artifacts": artifacts_top_class, "build": build_top_class}


def top_entries(root: Path, area: str) -> list[dict]:
    """Top-level entries of an area with size, latest mtime and class."""
    base = Path(root) / area
    out = []
    if not base.is_dir():
        return out
    classify = TOP_CLASSIFIERS[area]
    for child in sorted(base.iterdir(), key=lambda p: p.name.casefold()):
        size, latest = measure(child)
        out.append(
            {
                "name": child.name,
                "path": str(child),
                "rel": child.relative_to(Path(root)).as_posix(),
                "is_dir": child.is_dir() and not is_link(child),
                "size_bytes": size,
                "latest": latest,
                "class": classify(child),
            }
        )
    return out


def area_total(root: Path, area: str, entries: list[dict]) -> int:
    if area == "build":
        return managed_build_size(root)[0]
    return sum(e["size_bytes"] for e in entries)


def area_budget(area: str) -> int:
    return ARTIFACTS_BUDGET_BYTES if area == "artifacts" else BUILD_BUDGET_BYTES


def plan_prune(
    root: Path,
    area: str,
    grace_hours: float = DEFAULT_GRACE_HOURS,
    now: float | None = None,
) -> tuple[list[dict], dict]:
    """Oldest-first selection until the area is back under budget.

    Only CANDIDATE entries are selectable, and only once they are at least
    `grace_hours` old and at least TINY_BYTES large. Returns (selected,
    info) where info carries totals and what was skipped and why.
    """
    root = Path(root)
    now = time.time() if now is None else now
    budget = area_budget(area)
    entries = top_entries(root, area)
    total = area_total(root, area, entries)

    info = {
        "area": area,
        "budget_bytes": budget,
        "total_bytes": total,
        "grace_hours": grace_hours,
        "pinned": [e for e in entries if e["class"] == "KEEP-PINNED"],
        "ps1_owned": [e for e in entries if e["class"] == "PS1-OWNED"],
        "grace_skipped": [],
        "tiny_skipped": [],
    }
    if total <= budget:
        info["projected_bytes"] = total
        return [], info

    grace_s = grace_hours * 3600
    candidates = []
    for e in entries:
        if e["class"] != "CANDIDATE":
            continue
        if now - (e["latest"] or 0) < grace_s:
            info["grace_skipped"].append(e)
        elif e["size_bytes"] < TINY_BYTES:
            info["tiny_skipped"].append(e)
        else:
            candidates.append(e)
    candidates.sort(key=lambda e: (e["latest"] or 0, e["name"].casefold()))

    selected = []
    projected = total
    for e in candidates:
        if projected <= budget:
            break
        selected.append(e)
        projected -= e["size_bytes"]
    info["projected_bytes"] = projected
    return selected, info


# --- Safety helpers ------------------------------------------------------------


def is_tracked(root: Path, rel: str) -> bool:
    """True if git tracks anything at rel. Unknown (git errors) means True."""
    if not (Path(root) / ".git").exists():
        return False
    out = subprocess.run(
        ["git", "-C", str(root), "ls-files", "--", rel],
        capture_output=True, text=True, check=False,
    )
    if out.returncode != 0:
        return True  # fail safe: unknown means do not delete
    return bool([ln for ln in out.stdout.splitlines() if ln.strip()])


def release_lock_held(root: Path) -> bool:
    """True if build/.yohaku-release.lock exists and is exclusively held."""
    lock = Path(root) / "build" / ".yohaku-release.lock"
    if not lock.exists():
        return False
    try:
        fd = os.open(str(lock), os.O_RDWR)
    except OSError:
        return True
    try:
        if sys.platform == "win32":
            import msvcrt

            msvcrt.locking(fd, msvcrt.LK_NBLCK, 1)
            msvcrt.locking(fd, msvcrt.LK_UNLCK, 1)
        return False
    except OSError:
        return True
    finally:
        os.close(fd)


def strip_links(path: Path) -> int:
    """Remove symlink/junction entries inside path so the real targets
    outside the tree survive deletion of the tree itself.

    Links are collected in a top-down walk that never descends into a
    linked directory (descending could already delete target files), then
    removed deepest-first. rmdir on a junction removes the junction itself.
    """
    links: list[Path] = []
    for root, dirs, files in os.walk(path, topdown=True, followlinks=False):
        keep = []
        for name in dirs:
            p = Path(root) / name
            if is_link(p):
                links.append(p)
            else:
                keep.append(name)
        dirs[:] = keep
        for name in files:
            p = Path(root) / name
            if is_link(p):
                links.append(p)
    removed = 0
    for p in sorted(links, key=lambda q: len(q.parts), reverse=True):
        try:
            if p.is_dir():
                p.rmdir()
            else:
                p.unlink()
        except OSError:
            try:
                p.unlink()
            except OSError:
                continue
        removed += 1
    return removed


def rmtree_force(path: Path, failures: list[str]) -> None:
    """Windows-friendly rmtree: clear read-only flags and never abort midway."""

    def onerror(func, p, exc_info):
        try:
            os.chmod(p, stat.S_IWRITE | stat.S_IREAD)
            func(p)
        except OSError:
            failures.append(str(p))

    shutil.rmtree(path, onerror=onerror)


def manifest_for(root: Path, path: Path) -> dict:
    """File list (+ sizes) and SHA-256 of exe/dll/pak/utoc/ucas payloads."""
    root = Path(root)
    files = []
    hashes = {}

    def add_file(full: Path, rel: str) -> None:
        try:
            files.append({"path": rel, "size_bytes": full.stat().st_size})
        except OSError:
            files.append({"path": rel, "size_bytes": None})
        if full.suffix.casefold() in MANIFEST_EXTS:
            h = hashlib.sha256()
            try:
                with full.open("rb") as fh:
                    for chunk in iter(lambda: fh.read(1 << 20), b""):
                        h.update(chunk)
                hashes[rel] = h.hexdigest()
            except OSError:
                pass

    if path.is_dir() and not is_link(path):
        for dirpath, dirs, names in os.walk(path, followlinks=False):
            dirs[:] = [d for d in dirs if not is_link(Path(dirpath) / d)]
            for name in names:
                full = Path(dirpath) / name
                add_file(full, full.relative_to(path).as_posix())
    else:
        add_file(path, path.name)
    size, latest = measure(path)
    return {
        "path": Path(path).relative_to(root).as_posix(),
        "size_bytes": size,
        "latest_mtime": latest,
        "files": sorted(files, key=lambda f: f["path"]),
        "sha256": hashes,
    }


def write_manifest(root: Path, kind: str, selected: list[dict], info: dict) -> Path:
    """Write the prune manifest under build/retention-manifests/.

    Called before any deletion; if this fails the prune aborts.
    """
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    manifest_dir = Path(root) / "build" / "retention-manifests"
    manifest_dir.mkdir(parents=True, exist_ok=True)
    target_dir = manifest_dir / f"{stamp}-{kind}"
    target_dir.mkdir(parents=True, exist_ok=True)
    payload = {
        "command": kind,
        "created_at": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "repo": str(Path(root)),
        "budget_bytes": info["budget_bytes"],
        "total_before_bytes": info["total_bytes"],
        "projected_after_bytes": info["projected_bytes"],
        "grace_hours": info["grace_hours"],
        "entries": [manifest_for(root, Path(e["path"])) for e in selected],
    }
    path = target_dir / "manifest.json"
    path.write_text(json.dumps(payload, indent=1, ensure_ascii=False), encoding="utf-8")
    return path


def verify_before_delete(root: Path, area: str, entry: dict) -> str | None:
    """Re-check a planned entry right before deleting it.

    Returns None if deletion may proceed, else a human-readable reason.
    Hashing/manifest writing is slow; a concurrent build or promotion may
    have changed the picture since planning, so the plan is never trusted.
    """
    path = Path(entry["path"])
    if is_link(path):
        return "top-level link, skipped"
    try:
        resolved_root = Path(root).resolve(strict=True)
        resolved = path.resolve(strict=True)
    except (OSError, RuntimeError):
        return "path vanished or cannot be resolved, skipped"
    if not resolved.is_relative_to(resolved_root):
        return "outside workspace, skipped"
    if TOP_CLASSIFIERS[area](path) != "CANDIDATE":
        return "no longer a prune candidate, skipped"
    # The resolved entry itself must still be the planned top-level entry
    # (not a same-named replacement reached through a link).
    if resolved != resolved_root / Path(entry["rel"]):
        return "resolves elsewhere than planned, skipped"
    if is_tracked(root, entry["rel"]):
        return "git-tracked, skipped"
    return None


# --- Commands --------------------------------------------------------------------


def cmd_inventory(args) -> int:
    root = Path(args.root)
    artifacts_entries = top_entries(root, "artifacts")
    build_entries = top_entries(root, "build")
    ue_cache = {}
    ue_total = 0
    for name in ("Intermediate", "Saved", "Binaries", "DerivedDataCache"):
        size, latest = area_size(root, f"apps/ue/{name}")
        ue_cache[f"apps/ue/{name}"] = {"size_bytes": size, "latest": latest}
        ue_total += size
    report = {
        "repo": str(root),
        "generated_at": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "budgets_bytes": {
            "artifacts": ARTIFACTS_BUDGET_BYTES,
            "build_managed_excluding_windows_pin": BUILD_BUDGET_BYTES,
        },
        "areas": {
            "artifacts": {
                "size_bytes": sum(e["size_bytes"] for e in artifacts_entries),
                "budget_bytes": ARTIFACTS_BUDGET_BYTES,
            },
            "build_managed": {
                "size_bytes": managed_build_size(root)[0],
                "budget_bytes": BUILD_BUDGET_BYTES,
            },
            "build/windows (pinned current release)": {
                "size_bytes": build_windows_size(root),
                "budget_bytes": None,
            },
            "local-models (never deleted)": {
                "size_bytes": area_size(root, "local-models")[0],
                "warn_bytes": LOCAL_MODELS_WARN_BYTES,
            },
            "local-runtime (never deleted)": {
                "size_bytes": area_size(root, "local-runtime")[0],
                "warn_bytes": LOCAL_RUNTIME_WARN_BYTES,
            },
            ".git (report only)": {
                "size_bytes": area_size(root, ".git")[0],
                "warn_bytes": GIT_WARN_BYTES,
            },
            "apps/ue caches (cleanup-generated.ps1 -IncludeUeCache)": {
                "size_bytes": ue_total,
                "warn_bytes": UE_CACHE_WARN_BYTES,
                "parts": ue_cache,
            },
        },
        "artifacts_tops": artifacts_entries,
        "build_tops": build_entries,
    }
    text = json.dumps(report, indent=1, ensure_ascii=False)
    if getattr(args, "out", None):
        Path(args.out).write_text(text, encoding="utf-8")
        print(f"wrote {args.out}")
    else:
        print(text)
    return 0


def _gb(n: int) -> str:
    return f"{n / GiB:.2f} GiB"


def cmd_check(args) -> int:
    """Session-start guard: FAIL loudly when budgeted areas exceed caps."""
    root = Path(args.root)
    failures: list[str] = []
    warnings: list[str] = []

    artifacts_size = sum(e["size_bytes"] for e in top_entries(root, "artifacts"))
    print(f"artifacts: {_gb(artifacts_size)} (budget {_gb(ARTIFACTS_BUDGET_BYTES)})")
    if artifacts_size > ARTIFACTS_BUDGET_BYTES:
        failures.append(
            f"artifacts/ is {_gb(artifacts_size)} > {_gb(ARTIFACTS_BUDGET_BYTES)} budget; "
            "run prune-artifacts (dry-run first) and/or cleanup-generated.ps1 -Apply"
        )

    managed, _ = managed_build_size(root)
    windows_size = build_windows_size(root)
    print(
        f"build (managed, excl. pinned build/windows): {_gb(managed)} "
        f"(budget {_gb(BUILD_BUDGET_BYTES)}); build/windows: {_gb(windows_size)} (pinned, separate)"
    )
    if managed > BUILD_BUDGET_BYTES:
        failures.append(
            f"build/ managed size is {_gb(managed)} > {_gb(BUILD_BUDGET_BYTES)} budget; "
            "run prune-build (dry-run first) and/or cleanup-generated.ps1 -Apply"
        )
    if windows_size == 0:
        warnings.append(
            "build/windows is missing or empty: no current release on this machine "
            "(expected on a fresh clone; the launcher needs a promoted release)"
        )

    for rel, warn_bytes, label in (
        ("local-models", LOCAL_MODELS_WARN_BYTES, "local-models"),
        ("local-runtime", LOCAL_RUNTIME_WARN_BYTES, "local-runtime"),
        (".git", GIT_WARN_BYTES, ".git"),
    ):
        size = area_size(root, rel)[0]
        note = "report only" if label == ".git" else "never auto-deleted"
        print(f"{label}: {_gb(size)} (warn above {_gb(warn_bytes)}; {note})")
        if size > warn_bytes:
            warnings.append(f"{label}/ grew to {_gb(size)} (warn threshold {_gb(warn_bytes)}); "
                            "investigate before it becomes the problem")

    ue_total = sum(area_size(root, f"apps/ue/{n}")[0]
                   for n in ("Intermediate", "Saved", "Binaries", "DerivedDataCache"))
    print(f"apps/ue caches: {_gb(ue_total)} (warn above {_gb(UE_CACHE_WARN_BYTES)}; "
          "cleanup-generated.ps1 -IncludeUeCache owns these)")
    if ue_total > UE_CACHE_WARN_BYTES:
        warnings.append(f"apps/ue caches are {_gb(ue_total)}; consider cleanup-generated.ps1 "
                        "-Apply -IncludeUeCache with the editor closed")

    for w in warnings:
        print(f"[WARN] {w}")
    for f in failures:
        print(f"[FAIL] {f}")
    print(f"check: {len(failures)} FAIL, {len(warnings)} WARN")
    return 1 if failures else 0


def cmd_prune(args, area: str) -> int:
    root = Path(args.root)
    selected, info = plan_prune(root, area, grace_hours=args.grace_hours)
    kind = f"prune-{area}"
    print(
        f"{area}: total {_gb(info['total_bytes'])} (budget {_gb(info['budget_bytes'])}), "
        f"projected after prune {_gb(info['projected_bytes'])}"
    )
    for label, key in (
        ("KEEP-PINNED", "pinned"),
        ("PS1-OWNED (cleanup-generated.ps1)", "ps1_owned"),
        ("GRACE-SKIPPED", "grace_skipped"),
        ("TINY-SKIPPED", "tiny_skipped"),
    ):
        for e in info[key]:
            print(f"{label:34s} {_gb(e['size_bytes']):>10s}  {e['rel']}")
    for e in selected:
        print(f"{'DELETE' if args.apply else 'WOULD-DELETE':34s} {_gb(e['size_bytes']):>10s}  {e['rel']}")
    if info["projected_bytes"] > info["budget_bytes"]:
        print(
            "[WARN] still over budget after this prune: the remainder is pinned, "
            "grace-protected, tiny, or owned by cleanup-generated.ps1 generation "
            "retention (run it with -Apply)"
        )
    if not selected:
        print(f"{kind}: nothing to prune.")
        return 0
    if not args.apply:
        print("(dry-run; pass --apply)")
        return 0

    if release_lock_held(root):
        raise RetentionError(
            "build/.yohaku-release.lock is held (promotion in progress); prune aborted"
        )
    manifest_path = write_manifest(root, kind, selected, info)
    print(f"manifest: {manifest_path.relative_to(root).as_posix()}")

    failures: list[str] = []
    deleted = 0
    freed = 0
    for e in selected:
        # Manifest hashing is slow; re-verify against the live tree.
        reason = verify_before_delete(root, area, e)
        path = Path(e["path"])
        if reason is not None:
            print(f"SKIP ({reason}): {e['rel']}")
            continue
        if path.is_dir():
            removed_links = strip_links(path)
            if removed_links:
                print(f"  removed {removed_links} link entr(ies) inside {e['rel']} (targets preserved)")
        if path.is_dir():
            rmtree_force(path, failures)
        else:
            try:
                path.unlink()
            except OSError:
                failures.append(str(path))
        if not path.exists():
            deleted += 1
            freed += e["size_bytes"]
            print(f"DELETE {e['rel']}")
        else:
            failures.append(str(path))
    print(f"deleted {deleted}/{len(selected)} entries, freed approx {_gb(freed)}")
    if failures:
        print(f"failures ({len(failures)}):", file=sys.stderr)
        for failure in failures[:20]:
            print(f"  {failure}", file=sys.stderr)
        return 2
    return 0


def cmd_prune_artifacts(args) -> int:
    return cmd_prune(args, "artifacts")


def cmd_prune_build(args) -> int:
    return cmd_prune(args, "build")


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--root", default=str(REPO),
        help="repository root (default: parent of tools/); mainly for tests",
    )
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_inv = sub.add_parser("inventory", help="print sizes, budgets and top-level classes as JSON")
    p_inv.add_argument("--out", default=None, help="write JSON to this file instead of stdout")
    p_inv.set_defaults(fn=cmd_inventory)

    p_check = sub.add_parser("check", help="FAIL when a budgeted area exceeds its cap")
    p_check.set_defaults(fn=cmd_check)

    for name, fn in (("prune-artifacts", cmd_prune_artifacts), ("prune-build", cmd_prune_build)):
        p = sub.add_parser(name, help="delete oldest unpinned entries until under budget")
        p.add_argument("--apply", action="store_true", help="actually delete (default: dry-run)")
        p.add_argument("--grace-hours", type=float, default=DEFAULT_GRACE_HOURS,
                       help=f"skip entries modified within this many hours (default {DEFAULT_GRACE_HOURS:g})")
        p.set_defaults(fn=fn)

    args = parser.parse_args(argv)
    try:
        return args.fn(args)
    except RetentionError as exc:
        print(f"[FAIL] {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
