# mygit — a minimal Git implemented from scratch in C++

A command-line version control system that reimplements Git's core object model:
content-addressable blob/tree/commit storage, branches, checkout, and a
three-way merge over the commit DAG. No external dependencies — SHA-1 is
implemented in `sha1.hpp`, so it builds with just `g++`.

## Build

```
g++ -std=c++17 -O2 mygit.cpp -o mygit
```

## Commands

```
mygit init                  # create the .mygit repository
mygit add <file>            # hash a file into a blob and stage it
mygit commit -m "message"   # snapshot the staging area into history
mygit log                   # walk the commit DAG backwards from HEAD
mygit branch <name>         # create a branch at the current commit
mygit checkout <branch>     # switch branches, restore that snapshot
mygit merge <branch>        # three-way merge another branch into this one
mygit status                # show staged / modified files
```

## Quick demo

```
mygit init
echo "hello" > a.txt
mygit add a.txt
mygit commit -m "first commit"

mygit branch dev
mygit checkout dev
echo "changed on dev" > a.txt
mygit add a.txt
mygit commit -m "dev edit"

mygit checkout master
mygit merge dev
mygit log
```

## How it works (the four ideas)

1. **Hash content** — every file's bytes are SHA-1 hashed; the hash is its id.
2. **Store objects** — content is written to `.mygit/objects/<hash>`. Identical
   content hashes the same, so it's stored once (de-duplication).
3. **Move pointers** — branches (`.mygit/refs/heads/<name>`) and `HEAD` are just
   files holding a commit hash. Committing moves the branch pointer forward.
4. **Walk the graph** — history is a DAG of commits linked by `parent` fields.
   `log` traverses it; `merge` finds the lowest common ancestor and does a
   three-way file comparison.

## The object model

| Object  | Is                         | Stored as                                   |
|---------|----------------------------|---------------------------------------------|
| blob    | one file's contents        | raw bytes                                   |
| tree    | a directory snapshot       | lines of `filename blobhash`                |
| commit  | a point in history         | `tree`, `parent`(s), `time`, message        |
| ref     | a branch pointer           | a file containing one commit hash           |

## Why merge makes the history a DAG

A normal commit has **one** parent → history is a straight line. Branching gives
each branch its own line (still one parent each) → a tree. A **merge commit has
two parents** (both branch tips), which is a *convergence* a tree can't
represent — that's the moment the structure becomes a directed acyclic graph.
It stays acyclic because parents always already exist; commits only ever point
backward in time.

## Files

- `mygit.cpp` — the whole VCS engine, heavily commented.
- `sha1.hpp`  — self-contained SHA-1 (so no OpenSSL dependency).
- `build.sh`  — one-line build helper.
