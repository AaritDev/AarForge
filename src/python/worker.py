#!/usr/bin/env python3
"""ML backend used by AarForge's C++ command-line application."""

from __future__ import annotations

import hashlib
import json
import os
import re
import shutil
import sys
from pathlib import Path
from typing import Any


def fail(message: str) -> None:
    raise SystemExit(f"[ERROR] {message}")


def load_dataset(path: Path) -> list[dict[str, Any]]:
    if not path.is_file() or not os.access(path, os.R_OK):
        fail(f"Dataset does not exist or is unreadable: {path}")
    records: list[dict[str, Any]] = []
    errors: list[str] = []
    with path.open(encoding="utf-8") as stream:
        for line_number, line in enumerate(stream, start=1):
            if not line.strip():
                continue
            try:
                record = json.loads(line)
            except json.JSONDecodeError as exc:
                errors.append(f"line {line_number}: invalid JSON ({exc.msg})")
                continue
            if not isinstance(record, dict) or set(record) != {"messages"}:
                errors.append(f"line {line_number}: expected an object containing only 'messages'")
                continue
            messages = record["messages"]
            if not isinstance(messages, list) or not messages:
                errors.append(f"line {line_number}: 'messages' must be a non-empty array")
                continue
            roles: list[str] = []
            valid = True
            for index, message in enumerate(messages, start=1):
                if not isinstance(message, dict) or set(message) != {"role", "content"}:
                    errors.append(f"line {line_number}, message {index}: expected 'role' and 'content'")
                    valid = False
                    break
                role = message["role"]
                content = message["content"]
                if not isinstance(role, str) or role not in {"system", "user", "assistant"}:
                    errors.append(f"line {line_number}, message {index}: invalid role {role!r}")
                    valid = False
                    break
                if not isinstance(content, str) or not content.strip():
                    errors.append(f"line {line_number}, message {index}: content must be non-empty text")
                    valid = False
                    break
                roles.append(role)
            if not valid:
                continue
            body = roles[1:] if roles and roles[0] == "system" else []
            expected = ["user" if i % 2 == 0 else "assistant" for i in range(len(body))]
            if roles.count("system") != 1 or roles[0] != "system" or body != expected or not body or body[-1] != "assistant":
                errors.append(f"line {line_number}: messages must be system, then alternating user/assistant ending in assistant")
                continue
            records.append(record)
    if errors:
        fail("Dataset validation failed:\n" + "\n".join(f"  - {error}" for error in errors[:20]))
    if not records:
        fail("Dataset contains no non-empty JSONL conversations.")
    return records


def validate_dependency_versions(
    torch_version: str,
    transformers_version: str,
    trl_version: str,
) -> None:
    from packaging.version import InvalidVersion, Version

    version_limits = (
        ("PyTorch", torch_version.split("+", maxsplit=1)[0], Version("2.15.0"), False),
        ("Transformers", transformers_version, Version("5.17.0"), True),
        ("TRL", trl_version, Version("1.15.0"), True),
    )
    for package, version_string, maximum, inclusive in version_limits:
        try:
            actual = Version(version_string)
        except (InvalidVersion, TypeError) as exc:
            fail(f"Could not validate {package} version {version_string!r}: {exc}")
        if actual > maximum or (actual == maximum and not inclusive):
            operator = "<=" if inclusive else "<"
            fail(f"Incompatible {package} {actual}; AarForge requires {package} {operator} {maximum}.")


def _warmup_steps(total_training_steps: int) -> int:
    return (total_training_steps * 3 + 99) // 100


def _module_available(name: str) -> bool:
    import importlib.util

    try:
        return importlib.util.find_spec(name) is not None
    except (ImportError, ValueError):
        return False


def _create_hard_link(source: Path, destination: Path, description: str) -> None:
    try:
        os.link(source, destination)
    except OSError as exc:
        fail(f"Could not create a hard link for {description}: {exc}")


def preflight(require_device: bool = False) -> None:
    if sys.platform == "win32" and sys.version_info[:2] != (3, 12):
        fail(f"AarForge on Windows requires Python 3.12; found {sys.version.split()[0]}.")
    if sys.platform != "win32" and (sys.version_info < (3, 10) or sys.version_info >= (3, 14)):
        fail(f"AarForge on Linux requires Python 3.10–3.13; found {sys.version.split()[0]}.")
    required = (
        "packaging",
        "unsloth",
        "torch",
        "transformers",
        "trl",
        "datasets",
        "peft",
        "bitsandbytes",
        "huggingface_hub",
        "gguf",
        "google.protobuf",
        "sentencepiece",
        "mistral_common",
    )
    missing = [name for name in required if not _module_available(name)]
    if missing:
        fail("Missing Python dependencies: " + ", ".join(missing) + ". Re-run aarforge-install.")

    import unsloth
    import torch
    import transformers
    import trl
    import datasets
    import peft
    import bitsandbytes
    import huggingface_hub

    validate_dependency_versions(torch.__version__, transformers.__version__, trl.__version__)
    if not hasattr(trl, "SFTTrainer") or not hasattr(trl, "SFTConfig"):
        fail("Installed TRL is missing SFTTrainer or SFTConfig; re-run aarforge-install.")

    print(f"[INFO] Python {sys.version.split()[0]}")
    print(f"[INFO] Unsloth {getattr(unsloth, '__version__', 'installed')}")
    print(f"[INFO] PyTorch {torch.__version__}")
    print(f"[INFO] Transformers {transformers.__version__} | TRL {trl.__version__}")
    print(f"[INFO] Datasets {datasets.__version__} | PEFT {peft.__version__}")

    if not torch.cuda.is_available():
        if require_device:
            fail("No usable accelerator was found by PyTorch. For AMD, install a compatible ROCm PyTorch build.")
        print("[WARN] Python dependencies imported, but PyTorch cannot currently access a GPU.")
        return
    device_name = torch.cuda.get_device_name(0)
    backend = "ROCm/HIP" if getattr(torch.version, "hip", None) else "CUDA"
    print(f"[INFO] Accelerator backend {backend} | device {device_name}")


def train() -> None:
    from unsloth import FastLanguageModel
    from datasets import Dataset
    from transformers import AutoTokenizer
    from trl import SFTConfig, SFTTrainer
    import torch

    base_model = os.environ["AARFORGE_BASE_MODEL"]
    dataset_path = Path(os.environ["AARFORGE_DATASET"]).expanduser().resolve()
    run_dir = Path(os.environ["AARFORGE_RUN_DIR"]).resolve()
    adapter_dir = Path(os.environ["AARFORGE_ADAPTER_DIR"]).resolve()
    max_length = int(os.environ["AARFORGE_MAX_SEQ_LENGTH"])
    epochs = int(os.environ["AARFORGE_NUM_EPOCHS"])
    requested_steps = int(os.environ["AARFORGE_MAX_STEPS"])
    records = load_dataset(dataset_path)

    if not torch.cuda.is_available():
        fail("No usable CUDA/ROCm accelerator is available to PyTorch.")
    local_model = Path(base_model).expanduser()
    if local_model.is_dir() and (local_model / "adapter_config.json").is_file():
        fail("The selected base model is a LoRA adapter. Select its original base checkpoint.")

    print(f"[INFO] Loading tokenizer for {base_model}...")
    tokenizer = AutoTokenizer.from_pretrained(base_model, use_fast=True, trust_remote_code=False)
    if not getattr(tokenizer, "chat_template", None):
        fail("The selected model tokenizer has no chat template.")
    long_samples = []
    for row, record in enumerate(records, start=1):
        token_ids = tokenizer.apply_chat_template(
            record["messages"], tokenize=True, add_generation_prompt=False
        )
        if len(token_ids) > max_length - 32:
            long_samples.append((row, len(token_ids)))
    if long_samples:
        fail(f"Conversations exceed the {max_length}-token limit: {long_samples[:10]}")

    print("[INFO] Loading base model with 4-bit quantization...")
    model, tokenizer = FastLanguageModel.from_pretrained(
        model_name=base_model,
        max_seq_length=max_length,
        dtype=None,
        load_in_4bit=True,
    )
    module_names = {name.rsplit(".", 1)[-1] for name, _ in model.named_modules()}
    candidates = (
        "q_proj", "k_proj", "v_proj", "o_proj", "gate_proj", "up_proj",
        "down_proj", "query_key_value", "Wqkv", "c_attn", "c_proj",
    )
    targets = [name for name in candidates if name in module_names]
    if not targets:
        fail("Could not identify supported LoRA projection modules in this model.")
    if tokenizer.pad_token is None:
        if tokenizer.eos_token is None:
            fail("Tokenizer has neither a pad token nor EOS token.")
        tokenizer.pad_token = tokenizer.eos_token
    tokenizer.padding_side = "right"
    model = FastLanguageModel.get_peft_model(
        model,
        r=16,
        target_modules=targets,
        lora_alpha=16,
        lora_dropout=0.0,
        bias="none",
        use_gradient_checkpointing="unsloth",
        random_state=3407,
    )
    model.config.use_cache = False
    per_device_train_batch_size = 1
    gradient_accumulation_steps = 4
    steps_per_epoch = max(
        1,
        (len(records) + per_device_train_batch_size * gradient_accumulation_steps - 1)
        // (per_device_train_batch_size * gradient_accumulation_steps),
    )
    total_training_steps = requested_steps or steps_per_epoch * epochs
    training_args = SFTConfig(
        output_dir=str(run_dir / "trainer_output"),
        max_length=max_length,
        num_train_epochs=epochs,
        max_steps=requested_steps if requested_steps else -1,
        per_device_train_batch_size=per_device_train_batch_size,
        gradient_accumulation_steps=gradient_accumulation_steps,
        learning_rate=2e-4,
        logging_steps=1,
        save_strategy="steps" if requested_steps else "epoch",
        save_steps=max(1, min(25, requested_steps)) if requested_steps else 1,
        save_total_limit=2,
        optim="adamw_8bit",
        weight_decay=0.01,
        lr_scheduler_type="linear",
        warmup_steps=_warmup_steps(total_training_steps),
        bf16=bool(torch.cuda.is_bf16_supported()),
        fp16=not bool(torch.cuda.is_bf16_supported()),
        seed=3407,
        report_to="none",
        packing=False,
        assistant_only_loss=True,
    )
    trainer = SFTTrainer(
        model=model,
        args=training_args,
        train_dataset=Dataset.from_list(records),
        processing_class=tokenizer,
    )
    labels = next(iter(trainer.get_train_dataloader())).get("labels")
    if labels is None:
        fail("TRL did not produce labels; refusing to begin training.")
    supervised = int((labels != -100).sum().item())
    masked = int((labels == -100).sum().item())
    if supervised <= 0 or masked <= 0:
        fail("Assistant-only loss labels could not be verified for this model's chat template.")
    print(f"[INFO] Training {len(records)} conversations...")
    result = trainer.train()
    if trainer.state.global_step < 1:
        fail("Training completed without an optimizer step.")
    adapter_dir.mkdir(parents=True, exist_ok=False)
    trainer.save_model(str(adapter_dir))
    tokenizer.save_pretrained(str(adapter_dir))
    if not (adapter_dir / "adapter_config.json").is_file():
        fail("Adapter output could not be verified.")
    digest_builder = hashlib.sha256()
    with dataset_path.open("rb") as dataset_stream:
        for chunk in iter(lambda: dataset_stream.read(1024 * 1024), b""):
            digest_builder.update(chunk)
    digest = digest_builder.hexdigest()
    metadata = {
        "model_name": os.environ["AARFORGE_BOT_NAME"],
        "run_code": os.environ["AARFORGE_RUN_CODE"],
        "base_model": base_model,
        "dataset": str(dataset_path),
        "dataset_sha256": digest,
        "conversation_count": len(records),
        "global_step": int(trainer.state.global_step),
        "metrics": result.metrics,
    }
    (run_dir / "training_metadata.json").write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")
    print("[INFO] Adapter saved and verified.")


def export() -> None:
    from unsloth import FastLanguageModel

    adapter_dir = Path(os.environ["AARFORGE_ADAPTER_DIR"]).resolve()
    export_dir = Path(os.environ["AARFORGE_GGUF_DIR"]).resolve()
    model, tokenizer = FastLanguageModel.from_pretrained(
        model_name=str(adapter_dir),
        max_seq_length=int(os.environ["AARFORGE_MAX_SEQ_LENGTH"]),
        dtype=None,
        load_in_4bit=True,
    )
    print("[INFO] Merging adapter and exporting Q4_K_M GGUF...")
    model.save_pretrained_gguf(str(export_dir), tokenizer, quantization_method="q4_k_m")
    selected_directory = None
    selected_files: list[Path] = []
    for candidate_directory in (export_dir, Path(f"{export_dir}_gguf")):
        if not candidate_directory.is_dir():
            continue
        files = [path for path in candidate_directory.rglob("*.gguf") if path.is_file()]
        if any("mmproj" not in path.name.lower() for path in files):
            selected_directory = candidate_directory
            selected_files = files
            break
    if selected_directory is None:
        fail("GGUF export produced no main model files.")
    if selected_directory != export_dir:
        export_dir.mkdir(parents=True, exist_ok=True)
        moved_files = []
        for path in selected_files:
            destination = export_dir / path.name
            if destination.exists():
                fail(f"Cannot consolidate duplicate GGUF filename: {destination}")
            shutil.move(str(path), str(destination))
            moved_files.append(destination)
        selected_files = moved_files
        selected_directory = export_dir
    main_files = [path for path in selected_files if "mmproj" not in path.name.lower()]
    projectors = [path for path in selected_files if "mmproj" in path.name.lower()]
    valid = []
    for path in main_files:
        with path.open("rb") as stream:
            if stream.read(4) == b"GGUF":
                valid.append(path.resolve())
    if not valid:
        fail("Exported GGUF files failed header validation.")
    valid.sort(key=lambda path: ("q4_k_m" not in path.name.lower(), path.name))
    q4_files = [path for path in valid if "q4_k_m" in path.name.lower()]
    if q4_files:
        valid = q4_files
    shard_matches = [
        re.match(r"^(?P<stem>.+)-(?P<index>[0-9]{5})-of-(?P<total>[0-9]{5})\.gguf$", path.name, re.I)
        for path in valid
    ]
    if len(valid) > 1:
        if any(match is None for match in shard_matches):
            fail("Multiple non-sharded GGUF files were exported; refusing to choose ambiguously.")
        stems = {match.group("stem") for match in shard_matches if match}
        totals = {int(match.group("total")) for match in shard_matches if match}
        indices = sorted(int(match.group("index")) for match in shard_matches if match)
        if len(stems) != 1 or len(totals) != 1 or indices != list(range(1, next(iter(totals)) + 1)):
            fail("Exported GGUF shards are not one complete shard set.")
    output_dir = export_dir
    manifest = {
        "output_directory": str(output_dir),
        "main_model_files": [str(path) for path in valid],
        "mmproj_files": [str(path.resolve()) for path in projectors],
    }
    (output_dir / "export_manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    if len(valid) == 1:
        alias = output_dir / "main.gguf"
        if valid[0] != alias:
            _create_hard_link(valid[0], alias, "the Ollama GGUF reference without copying the model")
        from_value = alias
    else:
        import_dir = Path(os.environ["AARFORGE_RUN_DIR"]) / "ollama_import_shards"
        import_dir.mkdir(exist_ok=False)
        for path in valid:
            _create_hard_link(path, import_dir / path.name, f"GGUF shard {path.name}")
        from_value = import_dir / f"{next(iter(stems))}-*.gguf"
    prompt = os.environ["AARFORGE_SYSTEM_PROMPT"]
    if '"""' in prompt or "\x00" in prompt:
        fail("System prompt cannot contain triple quotes or NUL.")
    modelfile = (
        f"FROM {from_value.as_posix()}\n\nSYSTEM \"\"\"{prompt}\"\"\"\n\n"
        f"PARAMETER temperature {os.environ['AARFORGE_MODEL_TEMP']}\n"
    )
    (Path(os.environ["AARFORGE_RUN_DIR"]) / "Modelfile").write_text(modelfile, encoding="utf-8")
    print(f"[INFO] Export manifest: {output_dir / 'export_manifest.json'}")
    print("[INFO] Ollama Modelfile generated.")


def main() -> None:
    if len(sys.argv) != 2:
        fail("Usage: worker.py {preflight|device|validate|train|export}")
    action = sys.argv[1]
    if action == "preflight":
        preflight()
    elif action == "device":
        preflight(require_device=True)
    elif action == "validate":
        records = load_dataset(Path(os.environ["AARFORGE_DATASET"]).expanduser())
        print(f"[INFO] Dataset valid: {len(records)} conversation(s).")
    elif action == "train":
        train()
    elif action == "export":
        export()
    else:
        fail(f"Unknown worker action: {action}")


if __name__ == "__main__":
    try:
        main()
    except SystemExit:
        raise
    except Exception as exc:
        print(f"[ERROR] {type(exc).__name__}: {exc}")
        raise SystemExit(2)
