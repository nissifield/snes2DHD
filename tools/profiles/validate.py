#!/usr/bin/env python3
"""Validate authored profiles against the v1 JSON Schema."""

import argparse
import json
import math
from pathlib import Path
import sys


SCHEMA = Path(__file__).resolve().parents[2] / "profiles/schema/profile-v1.schema.json"
MAX_PROFILE_BYTES = 1024 * 1024


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate JSON key {key!r}")
        result[key] = value
    return result


def reject_constant(token):
    raise ValueError(f"non-finite JSON number {token}")


def finite_float(token):
    value = float(token)
    significand = token.lower().partition("e")[0]
    if not math.isfinite(value) or (value == 0 and significand.strip("-0.")):
        raise ValueError("JSON number out of finite double range")
    return value


def read_profile(path):
    if not path.is_file():
        raise ValueError("profile path is not a regular file")
    with path.open("rb") as source:
        raw = source.read(MAX_PROFILE_BYTES + 1)
    if len(raw) > MAX_PROFILE_BYTES:
        raise ValueError("profile exceeds 1 MiB limit")
    profile = json.loads(raw.decode("utf-8"), object_pairs_hook=unique_object,
                         parse_constant=reject_constant, parse_float=finite_float)
    # Python's JSON reader retains lone surrogate escapes that the runtime rejects.
    json.dumps(profile, ensure_ascii=False).encode("utf-8")
    return profile


def check_presets(profile):
    presets = profile.get("presets") or {}
    for index, scene in enumerate(profile.get("scenes") or []):
        preset = scene.get("preset")
        if preset is not None and preset not in presets:
            raise ValueError(f"$.scenes[{index}].preset: unknown preset {preset!r}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profiles", nargs="+", type=Path)
    args = parser.parse_args()

    try:
        from jsonschema import Draft202012Validator, exceptions, validators
    except ModuleNotFoundError as error:
        if error.name != "jsonschema":
            raise
        print("install the Python jsonschema package to validate profiles", file=sys.stderr)
        return 1

    # The runtime requires integer tokens without a decimal point or exponent.
    integer_tokens = Draft202012Validator.TYPE_CHECKER.redefine(
        "integer", lambda checker, value: type(value) is int)
    validator_type = validators.extend(Draft202012Validator, type_checker=integer_tokens)
    try:
        schema = json.loads(SCHEMA.read_text(encoding="utf-8"))
        Draft202012Validator.check_schema(schema)
    except (OSError, ValueError, exceptions.SchemaError) as error:
        print(f"{SCHEMA}: {error}", file=sys.stderr)
        return 1

    validator = validator_type(schema)
    status = 0
    for path in args.profiles:
        try:
            profile = read_profile(path)
            validator.validate(profile)
            check_presets(profile)
        except exceptions.ValidationError as error:
            print(f"{path}: {error.json_path}: {error.message}", file=sys.stderr)
            status = 1
        except (OSError, ValueError, RecursionError) as error:
            print(f"{path}: {error}", file=sys.stderr)
            status = 1
        else:
            print(f"{path}: valid profile v1")
    return status


if __name__ == "__main__":
    sys.exit(main())
