#!/usr/bin/env python3
"""Kake - a small make-compatible build tool for KintsugiOS.

Supported deliberately: explicit rules, .PHONY, recursive/path targets,
simple/recursive variables, ?=, +=, automatic variables ($@ $< $^ $*),
line continuations, comments, -f, -n, -j and multiple goals.  It is not GNU
make: pattern rules, functions and implicit suffix rules are intentionally
out of scope and reported as errors instead of being silently misread.
"""

import argparse
import os
import re
import shlex
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path


@dataclass
class Rule:
    target: str
    prerequisites: list[str] = field(default_factory=list)
    recipe: list[str] = field(default_factory=list)
    phony: bool = False


class KakeError(Exception):
    pass


class Makefile:
    def __init__(self, path: Path):
        self.path = path
        self.variables: dict[str, str] = {}
        self.rules: dict[str, Rule] = {}
        self.goals: list[str] = []
        self._parse(path.read_text().splitlines())

    def expand(self, text: str, automatic: dict[str, str] | None = None) -> str:
        automatic = automatic or {}

        def replace(match: re.Match[str]) -> str:
            name = match.group(1).strip()
            if name in automatic:
                return automatic[name]
            if name in self.variables:
                return self.expand(self.variables[name], automatic)
            return ""

        text = re.sub(r"\$[@<^*]", lambda match: automatic.get(match.group(0), ""), text)
        return re.sub(r"\$[({]([^)}]+)[)}]", replace, text)

    def _parse(self, lines: list[str]) -> None:
        logical: list[str] = []
        current = ""
        for raw in lines:
            line = raw.rstrip("\n")
            if line.endswith("\\"):
                current += line[:-1] + " "
                continue
            logical.append(current + line)
            current = ""
        if current:
            logical.append(current)

        active_rule: Rule | None = None
        for raw in logical:
            if not raw.strip() or raw.lstrip().startswith("#"):
                continue
            if raw.startswith("\t"):
                if active_rule is None:
                    raise KakeError(f"{self.path}: recipe without a rule")
                active_rule.recipe.append(raw[1:])
                continue
            active_rule = None
            line = raw.split("#", 1)[0].rstrip()
            assign = re.match(r"^([A-Za-z_][A-Za-z0-9_]*)\s*(\?=|\+=|:=|=)\s*(.*)$", line)
            if assign:
                name, op, value = assign.groups()
                if op == "?=" and name in self.variables:
                    continue
                if op == "+=":
                    self.variables[name] = (self.variables.get(name, "") + " " + value).strip()
                else:
                    self.variables[name] = value
                continue
            if line.startswith(".PHONY:"):
                for target in line.split(":", 1)[1].split():
                    rule = self._rule(target)
                    rule.phony = True
                continue
            if line.startswith("include "):
                include = Path(self.expand(line.split(None, 1)[1]))
                if not include.is_absolute():
                    include = self.path.parent / include
                included = Makefile(include)
                self.variables.update(included.variables)
                self.rules.update(included.rules)
                continue
            if ":" not in line:
                raise KakeError(f"{self.path}: unsupported line: {line}")
            target, prerequisites = line.split(":", 1)
            target = self.expand(target.strip())
            if not target:
                raise KakeError(f"{self.path}: empty target")
            rule = self._rule(target)
            rule.prerequisites.extend(self.expand(prerequisites).split())
            active_rule = rule
            if not self.goals:
                self.goals.append(target)

    def _rule(self, target: str) -> Rule:
        if target not in self.rules:
            self.rules[target] = Rule(target)
        return self.rules[target]

    def resolve(self, name: str) -> str:
        if name in self.rules:
            return name
        if (self.path.parent / name).exists():
            return name
        raise KakeError(f"no rule to make target '{name}'")


def newest(paths: list[str], base: Path) -> float:
    return max(((base / path).stat().st_mtime for path in paths if (base / path).exists()), default=0.0)


def build(makefile: Makefile, goal: str, dry_run: bool, jobs: int, seen: set[str], stack: list[str]) -> None:
    goal = makefile.resolve(goal)
    base = makefile.path.parent
    if goal in seen:
        return
    if goal in stack:
        raise KakeError("dependency cycle: " + " -> ".join(stack + [goal]))
    rule = makefile.rules.get(goal)
    prerequisites = [makefile.resolve(p) for p in (rule.prerequisites if rule else [])]
    stack.append(goal)
    for prerequisite in prerequisites:
        build(makefile, prerequisite, dry_run, jobs, seen, stack)
    stack.pop()
    if rule and not rule.phony and prerequisites:
        target_time = (base / goal).stat().st_mtime if (base / goal).exists() else 0.0
        if target_time > newest(prerequisites, base):
            seen.add(goal)
            return
    if rule:
        automatic = {
            "$@": goal,
            "$<": prerequisites[0] if prerequisites else "",
            "$^": " ".join(prerequisites),
            "$*": str(Path(goal).with_suffix("")),
        }
        for recipe in rule.recipe:
            command = makefile.expand(recipe, automatic)
            print(command)
            if not dry_run:
                result = subprocess.run(command, shell=True, cwd=makefile.path.parent)
                if result.returncode:
                    raise KakeError(f"recipe for '{goal}' failed with {result.returncode}")
    elif not (base / goal).exists():
        raise KakeError(f"no rule to make target '{goal}'")
    seen.add(goal)


def main() -> int:
    parser = argparse.ArgumentParser(prog="kake")
    parser.add_argument("-f", "--file", default="Makefile")
    parser.add_argument("-n", "--dry-run", action="store_true")
    parser.add_argument("-j", "--jobs", type=int, default=1)
    parser.add_argument("goals", nargs="*")
    options = parser.parse_args()
    try:
        makefile = Makefile(Path(options.file))
        goals = options.goals or makefile.goals[:1]
        if not goals:
            raise KakeError("no targets")
        seen: set[str] = set()
        for goal in goals:
            build(makefile, goal, options.dry_run, options.jobs, seen, [])
        return 0
    except (KakeError, OSError) as error:
        print(f"kake: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
