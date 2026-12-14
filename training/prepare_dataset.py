from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import sys
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path

IMAGE_EXTENSIONS = {".jpg", ".jpeg", ".png"}
EXPECTED_TRAIN = 1003
EXPECTED_VAL = 246
EXPECTED_TOTAL = 1249
GROUPING_RULE = "date_hour_from_filename_parts_0_2"


@dataclass(frozen=True)
class SelectedImage:
    name: str
    source: Path
    split: str
    group: str
    date: str
    destination: Path

    def to_manifest(self, dataset_root: Path) -> dict[str, str]:
        return {
            "name": self.name,
            "source": str(self.source),
            "source_relative_to_dataset": _relative_or_absolute(self.source, dataset_root),
            "destination": str(self.destination),
            "destination_relative_to_dataset": _relative_or_absolute(self.destination, dataset_root),
            "split": self.split,
            "group": self.group,
            "date": self.date,
        }


def _relative_or_absolute(path: Path, base: Path) -> str:
    try:
        return str(path.resolve().relative_to(base.resolve()))
    except Exception:
        return str(path)


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Reproducibly build training/images/{train,val} from a source photo folder. "
            "The script does not create labels, does not modify data.yaml, and does not run training."
        )
    )
    parser.add_argument(
        "--source",
        default=r"C:\Users\User\Desktop\ВКР\sorted\result",
        help="Source directory with photos (scanned recursively).",
    )
    parser.add_argument(
        "--dataset",
        default=str(Path(__file__).resolve().parent),
        help="Dataset root containing images/ and labels/ (default: script directory).",
    )
    parser.add_argument("--stride", type=int, default=10, help="Take every Nth image inside each date-hour group (default: 10).")
    parser.add_argument("--val-every", type=int, default=5, help="Put every Nth sorted group into val (default: 5).")

    parser.add_argument(
        "--date-range",
        action="append",
        default=[],
        metavar="YYYY-MM-DD:YYYY-MM-DD",
        help="Inclusive date range to include (can be repeated). Example: 2026-11-16:2026-11-20",
    )
    parser.add_argument(
        "--include-dates",
        default="",
        metavar="YYYY-MM-DD,...",
        help="Comma-separated dates to include (in addition to --date-range).",
    )
    parser.add_argument(
        "--exclude-dates",
        default="",
        metavar="YYYY-MM-DD,...",
        help="Comma-separated dates to exclude after include filtering.",
    )
    parser.add_argument(
        "--all-dates",
        action="store_true",
        help="Explicitly allow using all dates found in source (disables the mandatory date-filter guard).",
    )

    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Preview the selection and validation results without copying, deleting, or writing a manifest.",
    )
    parser.add_argument(
        "--manifest-out",
        default="",
        help="Manifest JSON path (default: <dataset>/dataset_manifest.json). Written only on real runs.",
    )
    parser.add_argument(
        "--prune-extra",
        action="store_true",
        help=(
            "On a real run, delete extra image files from images/train and images/val that are not in the planned selection. "
            "Without this flag, extra files cause an error."
        ),
    )
    parser.add_argument(
        "--strict-names",
        action=argparse.BooleanOptionalAction,
        default=True,
        help="Fail if a filename does not match the expected date_camera_hour_minute_second pattern (default: true).",
    )
    return parser.parse_args()


def parse_iso_date(value: str, label: str) -> str:
    value = value.strip()
    try:
        datetime.strptime(value, "%Y-%m-%d")
    except ValueError as exc:
        raise ValueError(f"Invalid {label} date '{value}', expected YYYY-MM-DD") from exc
    return value


def parse_date_list(value: str, label: str) -> list[str]:
    if not value.strip():
        return []
    return [parse_iso_date(part, label) for part in value.split(",") if part.strip()]


def parse_date_ranges(values: list[str]) -> list[tuple[str, str]]:
    ranges: list[tuple[str, str]] = []
    for raw in values:
        if ":" not in raw:
            raise ValueError(f"Invalid --date-range '{raw}', expected YYYY-MM-DD:YYYY-MM-DD")
        start_raw, end_raw = raw.split(":", 1)
        start = parse_iso_date(start_raw, "--date-range start")
        end = parse_iso_date(end_raw, "--date-range end")
        if start > end:
            raise ValueError(f"Invalid --date-range '{raw}': start is after end")
        ranges.append((start, end))
    return ranges


def group_key(path: Path) -> tuple[str, str]:
    parts = path.stem.split("_")
    if len(parts) >= 3:
        return parts[0], parts[2]
    return path.parent.name, "unknown"


def parse_name_parts(path: Path, strict_names: bool) -> tuple[str, str, str]:
    parts = path.stem.split("_")
    if len(parts) >= 5:
        date = parse_iso_date(parts[0], "filename")
        camera = parts[1]
        hour = parts[2]
        if len(hour) != 2 or not hour.isdigit() or not (0 <= int(hour) <= 23):
            raise ValueError(f"Invalid hour in filename '{path.name}'")
        if not camera:
            raise ValueError(f"Invalid camera id in filename '{path.name}'")
        return date, camera, hour

    if strict_names:
        raise ValueError(
            f"Filename does not match expected pattern YYYY-MM-DD_<cam>_HH_MM_SS.*: '{path.name}'"
        )
    # Fallback keeps legacy grouping behavior, but marks date as unknown.
    fallback = group_key(path)
    return fallback[0], "unknown", fallback[1]


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def collect_source_files(source: Path) -> list[Path]:
    files = sorted(
        path
        for path in source.rglob("*")
        if path.is_file() and path.suffix.lower() in IMAGE_EXTENSIONS
    )
    return files


def date_is_allowed(date: str, ranges: list[tuple[str, str]], include_dates: set[str], exclude_dates: set[str], all_dates: bool) -> bool:
    if date in exclude_dates:
        return False
    if all_dates:
        return True
    in_range = any(start <= date <= end for start, end in ranges)
    in_list = date in include_dates
    return in_range or in_list


def validate_filter_args(args: argparse.Namespace, ranges: list[tuple[str, str]], include_dates: list[str]) -> None:
    if args.all_dates:
        if ranges or include_dates or args.exclude_dates.strip():
            print("WARNING: --all-dates is set; explicit date filters are ignored as restrictions except --exclude-dates.", file=sys.stderr)
        return
    if not ranges and not include_dates:
        raise ValueError(
            "Refusing to build dataset without an explicit date filter. "
            "Provide --date-range and/or --include-dates, or pass --all-dates to acknowledge full-source selection."
        )


def ensure_unique_names(files: list[Path]) -> None:
    seen: dict[str, Path] = {}
    duplicates: list[tuple[str, str, str]] = []
    for path in files:
        existing = seen.get(path.name)
        if existing is None:
            seen[path.name] = path
        else:
            duplicates.append((path.name, str(existing), str(path)))
    if duplicates:
        lines = ["Duplicate source filenames detected; cannot build an unambiguous dataset:"]
        for name, first, second in duplicates[:20]:
            lines.append(f"  - {name}: {first} | {second}")
        if len(duplicates) > 20:
            lines.append(f"  ... and {len(duplicates) - 20} more")
        raise ValueError("\n".join(lines))


def build_selection(
    source_files: list[Path],
    dataset_root: Path,
    stride: int,
    val_every: int,
    ranges: list[tuple[str, str]],
    include_dates: set[str],
    exclude_dates: set[str],
    all_dates: bool,
    strict_names: bool,
) -> tuple[list[SelectedImage], dict[str, object]]:
    grouped: dict[tuple[str, str], list[Path]] = {}
    parsed_info: dict[Path, tuple[str, str, str]] = {}
    skipped_by_filter: list[Path] = []

    for path in source_files:
        date, _camera, hour = parse_name_parts(path, strict_names=strict_names)
        parsed_info[path] = (date, _camera, hour)
        if not date_is_allowed(date, ranges, include_dates, exclude_dates, all_dates):
            skipped_by_filter.append(path)
            continue
        key = (date, hour)
        grouped.setdefault(key, []).append(path)

    for key in grouped:
        grouped[key] = sorted(grouped[key])

    keys = sorted(grouped)
    val_keys = {key for index, key in enumerate(keys) if index % val_every == val_every - 1}

    selected: list[SelectedImage] = []
    for key in keys:
        split = "val" if key in val_keys else "train"
        for path in grouped[key][::stride]:
            date, _camera, hour = parsed_info[path]
            destination = dataset_root / "images" / split / path.name
            selected.append(
                SelectedImage(
                    name=path.name,
                    source=path,
                    split=split,
                    group=f"{date}-{hour}",
                    date=date,
                    destination=destination,
                )
            )

    counts = {
        "train": sum(1 for item in selected if item.split == "train"),
        "val": sum(1 for item in selected if item.split == "val"),
    }
    counts["total"] = counts["train"] + counts["val"]

    stats: dict[str, object] = {
        "source_images_total": len(source_files),
        "source_images_after_filter": sum(len(v) for v in grouped.values()),
        "source_images_skipped_by_filter": len(skipped_by_filter),
        "groups_total": len(keys),
        "val_groups_total": len(val_keys),
        "val_groups": [f"{d}-{h}" for d, h in sorted(val_keys)],
        "dates_found": sorted({d for d, _h in keys}),
        "groups": {f"{d}-{h}": len(grouped[(d, h)]) for d, h in keys},
    }
    return selected, stats


def scan_existing_images(dataset_root: Path) -> dict[str, list[Path]]:
    existing: dict[str, list[Path]] = {"train": [], "val": []}
    for split in ("train", "val"):
        split_dir = dataset_root / "images" / split
        if not split_dir.exists():
            existing[split] = []
            continue
        files = [p for p in split_dir.iterdir() if p.is_file() and p.suffix.lower() in IMAGE_EXTENSIONS]
        existing[split] = sorted(files)
    return existing


def ensure_no_cross_split_collisions(existing: dict[str, list[Path]]) -> None:
    train_names = {p.name for p in existing["train"]}
    val_names = {p.name for p in existing["val"]}
    overlap = sorted(train_names & val_names)
    if overlap:
        preview = ", ".join(overlap[:10])
        raise ValueError(
            f"Same image filename exists in both images/train and images/val ({len(overlap)}): {preview}"
        )


def validate_expected_counts(counts: dict[str, int]) -> None:
    if (
        counts["train"] != EXPECTED_TRAIN
        or counts["val"] != EXPECTED_VAL
        or counts["total"] != EXPECTED_TOTAL
    ):
        raise ValueError(
            "Selection counts do not match the required expected values: "
            f"expected train={EXPECTED_TRAIN}, val={EXPECTED_VAL}, total={EXPECTED_TOTAL}; "
            f"got train={counts['train']}, val={counts['val']}, total={counts['total']}"
        )


def validate_plan_against_existing(
    selected: list[SelectedImage],
    existing: dict[str, list[Path]],
    prune_extra: bool,
) -> dict[str, object]:
    ensure_no_cross_split_collisions(existing)

    planned_by_split: dict[str, dict[str, SelectedImage]] = {"train": {}, "val": {}}
    for item in selected:
        other_split = "val" if item.split == "train" else "train"
        if item.name in planned_by_split[item.split]:
            raise ValueError(f"Duplicate planned destination name within split '{item.split}': {item.name}")
        if item.name in planned_by_split[other_split]:
            raise ValueError(f"Same filename planned for both train and val: {item.name}")
        planned_by_split[item.split][item.name] = item

    report: dict[str, object] = {
        "already_present_matching": {"train": [], "val": []},
        "missing": {"train": [], "val": []},
        "extra": {"train": [], "val": []},
        "content_mismatches": [],
    }

    for split in ("train", "val"):
        existing_names = {p.name for p in existing[split]}
        planned_names = set(planned_by_split[split].keys())

        missing = sorted(planned_names - existing_names)
        extra = sorted(existing_names - planned_names)
        present = sorted(planned_names & existing_names)

        report["missing"][split] = missing
        report["extra"][split] = extra

        for name in present:
            item = planned_by_split[split][name]
            destination = item.destination
            src_hash = sha256_file(item.source)
            dst_hash = sha256_file(destination)
            if src_hash != dst_hash:
                report["content_mismatches"].append(
                    {
                        "split": split,
                        "name": name,
                        "source": str(item.source),
                        "destination": str(destination),
                        "source_sha256": src_hash,
                        "destination_sha256": dst_hash,
                    }
                )
            else:
                report["already_present_matching"][split].append(name)

    return report


def print_report(
    *,
    source: Path,
    dataset_root: Path,
    stride: int,
    val_every: int,
    ranges: list[tuple[str, str]],
    include_dates: list[str],
    exclude_dates: list[str],
    all_dates: bool,
    selected: list[SelectedImage],
    stats: dict[str, object],
    comparison: dict[str, object],
    dry_run: bool,
) -> None:
    counts = {
        "train": sum(1 for i in selected if i.split == "train"),
        "val": sum(1 for i in selected if i.split == "val"),
        "total": len(selected),
    }
    print(f"mode={'dry-run' if dry_run else 'apply'}")
    print(f"source={source}")
    print(f"dataset={dataset_root}")
    print(f"stride={stride}")
    print(f"val_every={val_every}")
    print(f"all_dates={all_dates}")
    print("date_ranges=" + (",".join(f"{a}:{b}" for a, b in ranges) if ranges else "<none>"))
    print("include_dates=" + (",".join(include_dates) if include_dates else "<none>"))
    print("exclude_dates=" + (",".join(exclude_dates) if exclude_dates else "<none>"))
    print(f"source_images_total={stats['source_images_total']}")
    print(f"source_images_after_filter={stats['source_images_after_filter']}")
    print(f"source_images_skipped_by_filter={stats['source_images_skipped_by_filter']}")
    print(f"groups_total={stats['groups_total']}")
    print(f"val_groups_total={stats['val_groups_total']}")
    print("val_groups=" + ",".join(stats["val_groups"]))
    print("dates_found=" + ",".join(stats["dates_found"]))
    print(f"expected_counts=train:{EXPECTED_TRAIN},val:{EXPECTED_VAL},total:{EXPECTED_TOTAL}")
    print(f"selected_counts=train:{counts['train']},val:{counts['val']},total:{counts['total']}")

    for split in ("train", "val"):
        missing = comparison["missing"][split]
        extra = comparison["extra"][split]
        matched = comparison["already_present_matching"][split]
        print(f"{split}_already_present_matching={len(matched)}")
        print(f"{split}_missing={len(missing)}")
        print(f"{split}_extra={len(extra)}")

    mismatches = comparison["content_mismatches"]
    print(f"content_mismatches={len(mismatches)}")
    for mismatch in mismatches[:10]:
        print(
            " mismatch:"
            f" split={mismatch['split']}"
            f" name={mismatch['name']}"
            f" source_sha256={mismatch['source_sha256']}"
            f" destination_sha256={mismatch['destination_sha256']}"
        )
    if len(mismatches) > 10:
        print(f" mismatch_truncated={len(mismatches) - 10}")

    print("planned_files_train_begin")
    for item in selected:
        if item.split == "train":
            print(f"TRAIN\t{item.group}\t{item.name}\t{item.source}")
    print("planned_files_train_end")
    print("planned_files_val_begin")
    for item in selected:
        if item.split == "val":
            print(f"VAL\t{item.group}\t{item.name}\t{item.source}")
    print("planned_files_val_end")


def fail(message: str) -> None:
    print(f"ERROR: {message}", file=sys.stderr)
    sys.exit(2)


def ensure_no_content_mismatches(comparison: dict[str, object]) -> None:
    mismatches = comparison["content_mismatches"]
    if not mismatches:
        return
    lines = [
        "Existing destination files have the same name but different content. "
        "No files were overwritten. Resolve these conflicts manually before rerunning:"
    ]
    for mismatch in mismatches[:20]:
        lines.append(
            f"- [{mismatch['split']}] {mismatch['name']}: "
            f"dst={mismatch['destination']} src={mismatch['source']} "
            f"dst_sha256={mismatch['destination_sha256']} src_sha256={mismatch['source_sha256']}"
        )
    if len(mismatches) > 20:
        lines.append(f"... and {len(mismatches) - 20} more")
    raise ValueError("\n".join(lines))


def ensure_no_extra_or_prune(
    *,
    comparison: dict[str, object],
    prune_extra: bool,
    dry_run: bool,
) -> list[Path]:
    extras: list[Path] = []
    for split in ("train", "val"):
        for name in comparison["extra"][split]:
            extras.append(Path(split) / name)  # placeholder; real paths resolved by caller
    # The caller will pass actual paths when pruning. Here we only decide.
    extra_count = sum(len(comparison["extra"][split]) for split in ("train", "val"))
    if extra_count == 0:
        return []
    if not prune_extra:
        lines = [
            "Extra image files were found in images/train or images/val and are not part of the planned selection. "
            "Refusing to continue to avoid mixing datasets. Use --prune-extra on a real run to remove only these extra image files:"
        ]
        for split in ("train", "val"):
            for name in comparison["extra"][split][:20]:
                lines.append(f"- {split}/{name}")
        remaining = extra_count - min(extra_count, 20)
        if remaining > 0:
            lines.append(f"... and {remaining} more")
        raise ValueError("\n".join(lines))
    if dry_run:
        # Dry-run never deletes.
        return []
    return []


def collect_extra_paths(dataset_root: Path, comparison: dict[str, object]) -> list[Path]:
    paths: list[Path] = []
    for split in ("train", "val"):
        split_dir = dataset_root / "images" / split
        for name in comparison["extra"][split]:
            paths.append(split_dir / name)
    return paths


def prune_extra_files(extra_paths: list[Path]) -> None:
    for path in extra_paths:
        # Safety: only remove files (not dirs) with expected image extensions inside images/train|val.
        if not path.exists() or not path.is_file():
            raise ValueError(f"Refusing to prune non-file path: {path}")
        if path.suffix.lower() not in IMAGE_EXTENSIONS:
            raise ValueError(f"Refusing to prune non-image file: {path}")
        path.unlink()


def copy_missing_files(selected: list[SelectedImage], comparison: dict[str, object], dataset_root: Path) -> int:
    missing_train = set(comparison["missing"]["train"])
    missing_val = set(comparison["missing"]["val"])
    copied = 0
    for split in ("train", "val"):
        (dataset_root / "images" / split).mkdir(parents=True, exist_ok=True)

    for item in selected:
        missing_set = missing_train if item.split == "train" else missing_val
        if item.name not in missing_set:
            continue
        destination = item.destination
        if destination.exists():
            # Should not happen because missing_set was derived from existing names,
            # but keep a strict guard to avoid overwriting.
            raise ValueError(f"Destination appeared during copy and would be overwritten: {destination}")
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(item.source, destination)

        # Post-copy integrity check: copied content must match source.
        src_hash = sha256_file(item.source)
        dst_hash = sha256_file(destination)
        if src_hash != dst_hash:
            raise ValueError(
                f"Post-copy hash mismatch for '{item.name}': source={src_hash} destination={dst_hash}. "
                "The copied file was left in place for inspection; no files were overwritten."
            )
        copied += 1
    return copied


def build_manifest(
    *,
    source: Path,
    dataset_root: Path,
    stride: int,
    val_every: int,
    ranges: list[tuple[str, str]],
    include_dates: list[str],
    exclude_dates: list[str],
    all_dates: bool,
    strict_names: bool,
    selected: list[SelectedImage],
    stats: dict[str, object],
    comparison: dict[str, object],
) -> dict[str, object]:
    return {
        "created_at_utc": datetime.now(timezone.utc).isoformat(),
        "script": str(Path(__file__).resolve()),
        "params": {
            "source": str(source),
            "dataset": str(dataset_root),
            "stride": stride,
            "val_every": val_every,
            "all_dates": all_dates,
            "date_ranges": [f"{a}:{b}" for a, b in ranges],
            "include_dates": include_dates,
            "exclude_dates": exclude_dates,
            "strict_names": strict_names,
            "expected_counts": {
                "train": EXPECTED_TRAIN,
                "val": EXPECTED_VAL,
                "total": EXPECTED_TOTAL,
            },
        },
        "grouping": {
            "rule": GROUPING_RULE,
            "description": "Group by (date, hour) parsed from filename parts[0] and parts[2] split by '_'.",
        },
        "split_rule": {
            "val_every": val_every,
            "description": "After sorting group keys, groups with index % val_every == val_every - 1 go to val.",
            "stride": stride,
            "stride_description": "Within each selected group, keep files at positions [::stride] after sorting.",
        },
        "source_stats": stats,
        "counts": {
            "train": sum(1 for i in selected if i.split == "train"),
            "val": sum(1 for i in selected if i.split == "val"),
            "total": len(selected),
        },
        "comparison_before_apply": {
            "already_present_matching": comparison["already_present_matching"],
            "missing": comparison["missing"],
            "extra": comparison["extra"],
            "content_mismatches": comparison["content_mismatches"],
        },
        "selected_files": {
            "train": [item.to_manifest(dataset_root) for item in selected if item.split == "train"],
            "val": [item.to_manifest(dataset_root) for item in selected if item.split == "val"],
        },
    }


def write_manifest_atomic(manifest_path: Path, manifest: dict[str, object]) -> None:
    manifest_path.parent.mkdir(parents=True, exist_ok=True)
    tmp_path = manifest_path.with_suffix(manifest_path.suffix + ".tmp")
    payload = json.dumps(manifest, ensure_ascii=False, indent=2)
    tmp_path.write_text(payload, encoding="utf-8")
    tmp_path.replace(manifest_path)


def main() -> None:
    args = parse_args()

    if args.stride < 1:
        fail("--stride must be at least 1")
    if args.val_every < 2:
        fail("--val-every must be at least 2")

    source = Path(args.source)
    dataset_root = Path(args.dataset)
    if not source.exists():
        fail(f"Source directory does not exist: {source}")
    if not dataset_root.exists():
        fail(f"Dataset directory does not exist: {dataset_root}")

    try:
        ranges = parse_date_ranges(args.date_range)
        include_dates = parse_date_list(args.include_dates, "--include-dates")
        exclude_dates = parse_date_list(args.exclude_dates, "--exclude-dates")
        validate_filter_args(args, ranges, include_dates)

        include_dates_set = set(include_dates)
        exclude_dates_set = set(exclude_dates)

        source_files = collect_source_files(source)
        if not source_files:
            raise ValueError(f"No image files found in source: {source}")

        # Validate naming/grouping up front for selected-source scope clarity.
        # (parse_name_parts is also called during build; this gives an early, explicit failure.)
        for path in source_files:
            date, _camera, _hour = parse_name_parts(path, strict_names=args.strict_names)
            # Only enforce naming strictly for files that would pass the date filter.
            # This allows unrelated files outside the selected scope to be ignored when strict_names is false.
            if args.strict_names:
                continue
            _ = date

        # When strict_names is true, ensure all source files match expected naming.
        # When false, only files that survive the date filter are required to be parseable.
        if args.strict_names:
            for path in source_files:
                parse_name_parts(path, strict_names=True)

        filtered_for_uniqueness: list[Path] = []
        for path in source_files:
            date, _camera, _hour = parse_name_parts(path, strict_names=args.strict_names)
            if date_is_allowed(date, ranges, include_dates_set, exclude_dates_set, args.all_dates):
                filtered_for_uniqueness.append(path)
        ensure_unique_names(filtered_for_uniqueness)

        selected, stats = build_selection(
            source_files=source_files,
            dataset_root=dataset_root,
            stride=args.stride,
            val_every=args.val_every,
            ranges=ranges,
            include_dates=include_dates_set,
            exclude_dates=exclude_dates_set,
            all_dates=args.all_dates,
            strict_names=args.strict_names,
        )

        if not selected:
            raise ValueError("Selection is empty after applying date filters and stride/val rules.")

        counts = {
            "train": sum(1 for item in selected if item.split == "train"),
            "val": sum(1 for item in selected if item.split == "val"),
            "total": len(selected),
        }
        validate_expected_counts(counts)

        existing = scan_existing_images(dataset_root)
        comparison = validate_plan_against_existing(selected, existing, prune_extra=args.prune_extra)

        print_report(
            source=source,
            dataset_root=dataset_root,
            stride=args.stride,
            val_every=args.val_every,
            ranges=ranges,
            include_dates=include_dates,
            exclude_dates=exclude_dates,
            all_dates=args.all_dates,
            selected=selected,
            stats=stats,
            comparison=comparison,
            dry_run=args.dry_run,
        )

        ensure_no_content_mismatches(comparison)

        extra_count = sum(len(comparison["extra"][split]) for split in ("train", "val"))
        if extra_count > 0 and not args.prune_extra:
            ensure_no_extra_or_prune(comparison=comparison, prune_extra=False, dry_run=args.dry_run)
        if extra_count > 0 and args.prune_extra and args.dry_run:
            print("NOTE: --prune-extra was requested, but dry-run does not delete files.")
        if extra_count > 0 and args.prune_extra and not args.dry_run:
            extra_paths = collect_extra_paths(dataset_root, comparison)
            print(f"Pruning extra image files: {len(extra_paths)}")
            prune_extra_files(extra_paths)
            # Re-scan after prune to ensure state is clean.
            existing_after = scan_existing_images(dataset_root)
            comparison_after = validate_plan_against_existing(selected, existing_after, prune_extra=False)
            ensure_no_content_mismatches(comparison_after)
            extra_after = sum(len(comparison_after["extra"][split]) for split in ("train", "val"))
            if extra_after != 0:
                raise ValueError("Extra files remain after prune; refusing to continue.")
            comparison = comparison_after

        if args.dry_run:
            print("dry_run_complete=true")
            print("manifest_written=false")
            return

        copied = copy_missing_files(selected, comparison, dataset_root)

        # Final verification: all planned files exist and match source content.
        existing_final = scan_existing_images(dataset_root)
        comparison_final = validate_plan_against_existing(selected, existing_final, prune_extra=False)
        ensure_no_content_mismatches(comparison_final)
        missing_final = sum(len(comparison_final["missing"][split]) for split in ("train", "val"))
        extra_final = sum(len(comparison_final["extra"][split]) for split in ("train", "val"))
        if missing_final != 0 or extra_final != 0:
            raise ValueError(
                f"Final verification failed: missing={missing_final}, extra={extra_final}. "
                "Manifest will not be written."
            )

        manifest_path = Path(args.manifest_out) if args.manifest_out else (dataset_root / "dataset_manifest.json")
        manifest = build_manifest(
            source=source,
            dataset_root=dataset_root,
            stride=args.stride,
            val_every=args.val_every,
            ranges=ranges,
            include_dates=include_dates,
            exclude_dates=exclude_dates,
            all_dates=args.all_dates,
            strict_names=args.strict_names,
            selected=selected,
            stats=stats,
            comparison=comparison,
        )
        # Record actual copy outcome.
        manifest["apply_result"] = {
            "copied_files": copied,
            "pruned_extra_files": extra_count if args.prune_extra else 0,
            "dry_run": False,
        }
        write_manifest_atomic(manifest_path, manifest)

        print(f"copied_files={copied}")
        print(f"manifest_written=true")
        print(f"manifest_path={manifest_path}")

    except ValueError as exc:
        fail(str(exc))


if __name__ == "__main__":
    main()
