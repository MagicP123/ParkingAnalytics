from __future__ import annotations

import argparse
import shutil
from pathlib import Path

IMAGE_EXTENSIONS = {".jpg", ".jpeg", ".png"}


def group_key(path: Path) -> tuple[str, str]:
    parts = path.stem.split("_")
    if len(parts) >= 3:
        return parts[0], parts[2]
    return path.parent.name, "unknown"


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", default=r"C:\Users\User\Desktop\ВКР\sorted\result")
    parser.add_argument("--dataset", default=str(Path(__file__).resolve().parent))
    parser.add_argument("--stride", type=int, default=10)
    parser.add_argument("--val-every", type=int, default=5)
    return parser.parse_args()


def main() -> None:
    args = parse_args()
    if args.stride < 1:
        raise ValueError("--stride must be at least 1")
    if args.val_every < 2:
        raise ValueError("--val-every must be at least 2")

    source = Path(args.source)
    dataset = Path(args.dataset)
    for directory in (
        dataset / "images" / "train",
        dataset / "images" / "val",
        dataset / "labels" / "train",
        dataset / "labels" / "val",
    ):
        directory.mkdir(parents=True, exist_ok=True)

    files = sorted(
        path
        for path in source.rglob("*")
        if path.is_file() and path.suffix.lower() in IMAGE_EXTENSIONS
    )
    grouped: dict[tuple[str, str], list[Path]] = {}
    for path in files:
        grouped.setdefault(group_key(path), []).append(path)

    keys = sorted(grouped)
    val_keys = {
        key for index, key in enumerate(keys) if index % args.val_every == args.val_every - 1
    }
    counts = {"train": 0, "val": 0}

    for key in keys:
        split = "val" if key in val_keys else "train"
        for path in grouped[key][:: args.stride]:
            destination = dataset / "images" / split / path.name
            if not destination.exists():
                shutil.copy2(path, destination)
            counts[split] += 1

    print(f"source_images={len(files)}")
    print(f"groups={len(keys)}")
    print(f"selected_images={counts['train'] + counts['val']}")
    print(f"train_images={counts['train']}")
    print(f"val_images={counts['val']}")
    print("val_groups=" + ",".join("-".join(key) for key in sorted(val_keys)))


if __name__ == "__main__":
    main()
