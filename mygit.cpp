// mygit.cpp
// ===========================================================================
// mygit — a minimal Git-like version control system implemented from scratch.
//
// WHAT THIS PROGRAM IS:
//   A command-line tool that stores snapshots of the files in a directory over
//   time, lets you branch, switch between snapshots, and merge branches back
//   together — reimplementing Git's core object model in C++.
//
// THE FOUR-IDEA CORE (everything reduces to these):
//   1. hash content  -> every piece of content gets a SHA-1 id
//   2. store objects -> content is written to .mygit/objects/<hash>
//   3. move pointers -> branches (refs) and HEAD are just files holding a hash
//   4. walk the graph-> log/merge traverse the commit DAG via parent links
//
// THE OBJECT MODEL (mirrors real Git):
//   BLOB   = the raw contents of one file.
//   TREE   = a directory snapshot: a list of  "filename -> blob-hash" lines.
//   COMMIT = a snapshot in history: points to ONE tree + its PARENT commit(s),
//            plus a message. A MERGE commit points to TWO parents — this is
//            what turns the commit history from a line/tree into a DAG.
//   REFS   = branch pointers under .mygit/refs/heads/<branch>, each a file
//            containing a commit hash. HEAD says which branch we are on.
//
// ON-DISK LAYOUT created by `init`:
//   .mygit/
//     HEAD                     -> e.g. "ref: refs/heads/master"
//     index                    -> staging area: "filename <space> blobhash" lines
//     objects/<40-hex-hash>    -> every blob, tree, and commit, one file each
//     refs/heads/<branch>      -> file containing the branch's tip commit hash
//
// COMMANDS: init, add, commit, log, branch, checkout, merge, status
//
// BUILD:   g++ -std=c++17 -O2 mygit.cpp -o mygit
// ===========================================================================

#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <filesystem>
#include <ctime>
#include "sha1.hpp"

namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// Small filesystem / string helpers
// ---------------------------------------------------------------------------

// The repository metadata directory. All our state lives under here.
static const std::string GITDIR = ".mygit";

// Read an entire file into a string. Returns "" if the file does not exist.
static std::string readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return "";
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Write a string to a file (overwrites). Creates parent dirs if needed.
static void writeFile(const std::string& path, const std::string& content) {
    fs::path p(path);
    if (p.has_parent_path()) fs::create_directories(p.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << content;
}

// Trim leading/trailing whitespace (used when reading ref/HEAD files).
static std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

// Is this repository initialized? (Does .mygit exist?)
static bool repoExists() {
    return fs::exists(GITDIR);
}

// ---------------------------------------------------------------------------
// Object storage — the "content-addressable" layer
//
// storeObject(): hash the content, write it to objects/<hash>, return the hash.
//   Because the filename IS the hash of the content, storing identical content
//   twice writes the same file — automatic de-duplication, exactly like Git.
// loadObject(): read the content back given its hash.
// ---------------------------------------------------------------------------

static std::string objectPath(const std::string& hash) {
    return GITDIR + "/objects/" + hash;
}

static std::string storeObject(const std::string& content) {
    std::string hash = sha1_hex(content);
    std::string path = objectPath(hash);
    if (!fs::exists(path)) {      // skip the write if we already have this content
        writeFile(path, content);
    }
    return hash;
}

static std::string loadObject(const std::string& hash) {
    return readFile(objectPath(hash));
}

// ---------------------------------------------------------------------------
// HEAD and refs — the "pointers"
//
//   HEAD holds "ref: refs/heads/<branch>" telling us which branch is current.
//   Each branch file holds the hash of the commit at that branch's tip.
// ---------------------------------------------------------------------------

// Return the current branch name by parsing HEAD (e.g. "master").
static std::string currentBranch() {
    std::string head = trim(readFile(GITDIR + "/HEAD"));   // "ref: refs/heads/master"
    const std::string prefix = "ref: refs/heads/";
    if (head.rfind(prefix, 0) == 0) return head.substr(prefix.size());
    return "";
}

// Path to a branch's ref file.
static std::string branchRefPath(const std::string& branch) {
    return GITDIR + "/refs/heads/" + branch;
}

// The commit hash the given branch currently points to ("" if no commits yet).
static std::string branchCommit(const std::string& branch) {
    return trim(readFile(branchRefPath(branch)));
}

// The commit hash HEAD ultimately resolves to (current branch's tip).
static std::string headCommit() {
    return branchCommit(currentBranch());
}

// Move the current branch to point at a new commit hash.
static void updateCurrentBranch(const std::string& commitHash) {
    writeFile(branchRefPath(currentBranch()), commitHash + "\n");
}

// ---------------------------------------------------------------------------
// The index (staging area)
//
//   A plain text file, one entry per line: "<filename> <blobhash>".
//   `add` puts entries here; `commit` reads them to build a tree.
//   We model it in memory as an ordered map filename -> blobhash.
// ---------------------------------------------------------------------------

static std::map<std::string, std::string> readIndex() {
    std::map<std::string, std::string> idx;
    std::istringstream ss(readFile(GITDIR + "/index"));
    std::string line;
    while (std::getline(ss, line)) {
        line = trim(line);
        if (line.empty()) continue;
        size_t sp = line.find(' ');
        if (sp == std::string::npos) continue;
        std::string name = line.substr(0, sp);
        std::string hash = line.substr(sp + 1);
        idx[name] = hash;
    }
    return idx;
}

static void writeIndex(const std::map<std::string, std::string>& idx) {
    std::ostringstream ss;
    for (auto& [name, hash] : idx) ss << name << " " << hash << "\n";
    writeFile(GITDIR + "/index", ss.str());
}

// ---------------------------------------------------------------------------
// Tree objects
//
//   A tree is just the serialized snapshot of the staging area: the same
//   "filename blobhash" lines. Building a tree = serialize the index, hash it,
//   store it. Reading a tree gives back the filename->blobhash map.
// ---------------------------------------------------------------------------

static std::string buildTreeFromIndex(const std::map<std::string, std::string>& idx) {
    std::ostringstream ss;
    for (auto& [name, hash] : idx) ss << name << " " << hash << "\n";
    return storeObject(ss.str());   // returns the tree's hash
}

static std::map<std::string, std::string> readTree(const std::string& treeHash) {
    std::map<std::string, std::string> files;
    if (treeHash.empty()) return files;
    std::istringstream ss(loadObject(treeHash));
    std::string line;
    while (std::getline(ss, line)) {
        line = trim(line);
        if (line.empty()) continue;
        size_t sp = line.find(' ');
        if (sp == std::string::npos) continue;
        files[line.substr(0, sp)] = line.substr(sp + 1);
    }
    return files;
}

// ---------------------------------------------------------------------------
// Commit objects
//
//   Serialized format (plain text):
//       tree <treehash>
//       parent <commithash>        (zero, one, or — for a merge — two of these)
//       time <unix timestamp>
//       <blank line>
//       <commit message>
//
//   parseCommit() pulls these fields back out. Multiple parents are the whole
//   reason the history is a DAG.
// ---------------------------------------------------------------------------

struct Commit {
    std::string tree;                    // hash of the tree (this snapshot's files)
    std::vector<std::string> parents;    // 0 = first commit, 1 = normal, 2 = merge
    std::string message;
    std::string time;
    std::string hash;                    // the commit's own hash (filled by loader)
};

// Create and store a commit object; returns its hash.
static std::string writeCommit(const std::string& treeHash,
                               const std::vector<std::string>& parents,
                               const std::string& message) {
    std::ostringstream ss;
    ss << "tree " << treeHash << "\n";
    for (auto& p : parents) ss << "parent " << p << "\n";
    ss << "time " << std::time(nullptr) << "\n";
    ss << "\n" << message << "\n";
    return storeObject(ss.str());
}

// Load and parse a commit given its hash.
static Commit parseCommit(const std::string& hash) {
    Commit c;
    c.hash = hash;
    std::string raw = loadObject(hash);
    std::istringstream ss(raw);
    std::string line;
    bool inBody = false;
    std::ostringstream body;
    while (std::getline(ss, line)) {
        if (inBody) { body << line << "\n"; continue; }
        if (line.empty()) { inBody = true; continue; } // blank line => body starts
        if (line.rfind("tree ", 0) == 0)        c.tree = trim(line.substr(5));
        else if (line.rfind("parent ", 0) == 0) c.parents.push_back(trim(line.substr(7)));
        else if (line.rfind("time ", 0) == 0)   c.time = trim(line.substr(5));
    }
    c.message = trim(body.str());
    return c;
}

// ===========================================================================
// COMMANDS
// ===========================================================================

// ---- init: create the .mygit directory skeleton --------------------------
static int cmd_init() {
    if (repoExists()) { std::cout << "Already a mygit repository.\n"; return 0; }
    fs::create_directories(GITDIR + "/objects");
    fs::create_directories(GITDIR + "/refs/heads");
    // Point HEAD at the (not-yet-existing) master branch.
    writeFile(GITDIR + "/HEAD", "ref: refs/heads/master\n");
    writeFile(GITDIR + "/index", "");
    std::cout << "Initialized empty mygit repository in ./" << GITDIR << "\n";
    return 0;
}

// ---- add <file>: hash the file into a blob and stage it -------------------
static int cmd_add(const std::string& filename) {
    if (!repoExists())        { std::cerr << "Not a mygit repo. Run 'mygit init'.\n"; return 1; }
    if (!fs::exists(filename)){ std::cerr << "No such file: " << filename << "\n"; return 1; }

    std::string content = readFile(filename);   // read the working-copy bytes
    std::string blobHash = storeObject(content);// hash + store as a blob

    auto idx = readIndex();                      // update the staging area
    idx[filename] = blobHash;
    writeIndex(idx);

    std::cout << "Staged " << filename << " (" << blobHash.substr(0, 7) << ")\n";
    return 0;
}

// ---- commit -m "msg": snapshot the staging area into history --------------
static int cmd_commit(const std::string& message) {
    if (!repoExists()) { std::cerr << "Not a mygit repo. Run 'mygit init'.\n"; return 1; }

    auto idx = readIndex();
    if (idx.empty()) { std::cerr << "Nothing staged to commit.\n"; return 1; }

    std::string treeHash = buildTreeFromIndex(idx);   // freeze the snapshot into a tree

    // The parent of the new commit is wherever the current branch points now.
    std::vector<std::string> parents;
    std::string parent = headCommit();
    if (!parent.empty()) parents.push_back(parent);

    std::string commitHash = writeCommit(treeHash, parents, message);
    updateCurrentBranch(commitHash);   // move the branch pointer forward

    std::cout << "[" << currentBranch() << " " << commitHash.substr(0, 7) << "] "
              << message << "\n";
    return 0;
}

// ---- log: walk the commit DAG backwards from HEAD -------------------------
static int cmd_log() {
    if (!repoExists()) { std::cerr << "Not a mygit repo.\n"; return 1; }

    // We do a traversal of the DAG starting at HEAD, following parent links.
    // A set guards against visiting a commit twice (merges make histories
    // reconverge, so the same ancestor can be reachable via two paths).
    std::set<std::string> seen;
    std::vector<std::string> stack = { headCommit() };

    while (!stack.empty()) {
        std::string h = stack.back();
        stack.pop_back();
        if (h.empty() || seen.count(h)) continue;
        seen.insert(h);

        Commit c = parseCommit(h);
        std::cout << "commit " << c.hash << "\n";
        if (c.parents.size() == 2)                       // show that a merge happened
            std::cout << "Merge:  " << c.parents[0].substr(0,7)
                      << " " << c.parents[1].substr(0,7) << "\n";
        std::cout << "    " << c.message << "\n\n";

        for (auto& p : c.parents) stack.push_back(p);    // enqueue ancestors
    }
    return 0;
}

// ---- branch <name>: create a new branch at the current commit -------------
static int cmd_branch(const std::string& name) {
    if (!repoExists()) { std::cerr << "Not a mygit repo.\n"; return 1; }
    std::string cur = headCommit();
    if (cur.empty()) { std::cerr << "Cannot branch before first commit.\n"; return 1; }
    writeFile(branchRefPath(name), cur + "\n");  // new ref points to same commit
    std::cout << "Created branch '" << name << "' at " << cur.substr(0, 7) << "\n";
    return 0;
}

// Restore the working directory to match a given tree (used by checkout/merge).
static void restoreWorkingTree(const std::string& treeHash) {
    auto files = readTree(treeHash);
    for (auto& [name, blobHash] : files) {
        writeFile(name, loadObject(blobHash));
    }
}

// ---- checkout <branch>: switch branches and restore its snapshot ----------
static int cmd_checkout(const std::string& branch) {
    if (!repoExists()) { std::cerr << "Not a mygit repo.\n"; return 1; }
    if (!fs::exists(branchRefPath(branch))) {
        std::cerr << "No such branch: " << branch << "\n"; return 1;
    }
    // Point HEAD at the requested branch.
    writeFile(GITDIR + "/HEAD", "ref: refs/heads/" + branch + "\n");

    // Rebuild the working files and the index from that branch's snapshot.
    std::string commit = branchCommit(branch);
    Commit c = parseCommit(commit);
    restoreWorkingTree(c.tree);

    std::map<std::string, std::string> idx = readTree(c.tree);
    writeIndex(idx);

    std::cout << "Switched to branch '" << branch << "'\n";
    return 0;
}

// ---- merge: three-way merge of another branch into the current one --------
//
//   Steps:
//     1. Find the lowest common ancestor (LCA) of the two branch tips — the
//        commit where they diverged. This is the graph part of the project.
//     2. Three-way compare each file across BASE(ancestor)/OURS/THEIRS.
//     3. Auto-merge where only one side changed; flag CONFLICT where both did.
//     4. If clean, write a MERGE commit with TWO parents (=> DAG).
// ---------------------------------------------------------------------------

// Collect every ancestor of a commit (including itself) into a set.
// Used to compute the common ancestor.
static void collectAncestors(const std::string& start, std::set<std::string>& out) {
    std::vector<std::string> stack = { start };
    while (!stack.empty()) {
        std::string h = stack.back(); stack.pop_back();
        if (h.empty() || out.count(h)) continue;
        out.insert(h);
        for (auto& p : parseCommit(h).parents) stack.push_back(p);
    }
}

// Lowest common ancestor: the newest commit reachable from BOTH tips.
// Simple approach: gather all ancestors of A, then BFS from B and return the
// first B-ancestor that is also an A-ancestor (B is walked newest-first).
static std::string findLCA(const std::string& a, const std::string& b) {
    std::set<std::string> ancestorsOfA;
    collectAncestors(a, ancestorsOfA);

    std::set<std::string> seen;
    std::vector<std::string> stack = { b };
    while (!stack.empty()) {
        std::string h = stack.back(); stack.pop_back();
        if (h.empty() || seen.count(h)) continue;
        seen.insert(h);
        if (ancestorsOfA.count(h)) return h;   // first shared commit found
        for (auto& p : parseCommit(h).parents) stack.push_back(p);
    }
    return "";  // unrelated histories (no common ancestor)
}

static int cmd_merge(const std::string& otherBranch) {
    if (!repoExists()) { std::cerr << "Not a mygit repo.\n"; return 1; }
    if (!fs::exists(branchRefPath(otherBranch))) {
        std::cerr << "No such branch: " << otherBranch << "\n"; return 1;
    }

    std::string ours   = headCommit();               // current branch tip
    std::string theirs = branchCommit(otherBranch);  // branch being merged in
    if (ours.empty() || theirs.empty()) { std::cerr << "Nothing to merge.\n"; return 1; }
    if (ours == theirs) { std::cout << "Already up to date.\n"; return 0; }

    std::string base = findLCA(ours, theirs);        // the split point (BASE)

    // Load the three file snapshots we compare.
    auto baseFiles   = readTree(parseCommit(base).tree);
    auto ourFiles    = readTree(parseCommit(ours).tree);
    auto theirFiles  = readTree(parseCommit(theirs).tree);

    // The union of all filenames appearing in any of the three snapshots.
    std::set<std::string> allNames;
    for (auto& [n, _] : baseFiles)  allNames.insert(n);
    for (auto& [n, _] : ourFiles)   allNames.insert(n);
    for (auto& [n, _] : theirFiles) allNames.insert(n);

    std::map<std::string, std::string> merged;   // resulting filename -> blobhash
    std::vector<std::string> conflicts;

    for (const std::string& name : allNames) {
        std::string b = baseFiles.count(name)  ? baseFiles[name]  : "";
        std::string o = ourFiles.count(name)   ? ourFiles[name]   : "";
        std::string t = theirFiles.count(name) ? theirFiles[name] : "";

        // The three-way decision, purely by comparing content hashes:
        if (o == t) {
            if (!o.empty()) merged[name] = o;                 // both same (or both deleted)
        } else if (o == b) {
            if (!t.empty()) merged[name] = t;                 // only THEIRS changed -> take theirs
        } else if (t == b) {
            if (!o.empty()) merged[name] = o;                 // only OURS changed -> take ours
        } else {
            // Both sides changed the same file differently => CONFLICT.
            conflicts.push_back(name);
            // Write both versions into the file with markers, like real Git.
            std::string conflictBody =
                "<<<<<<< ours\n"   + (o.empty() ? "" : loadObject(o)) +
                "=======\n"        + (t.empty() ? "" : loadObject(t)) +
                ">>>>>>> theirs\n";
            writeFile(name, conflictBody);
            merged[name] = o.empty() ? t : o;  // keep something staged for reference
        }
    }

    if (!conflicts.empty()) {
        std::cout << "CONFLICT in:\n";
        for (auto& c : conflicts) std::cout << "  " << c << "\n";
        std::cout << "Resolve the files, then 'add' and 'commit' manually.\n";
        // We do NOT create a merge commit on conflict — user must resolve first.
        return 1;
    }

    // Clean merge: materialize merged files, build a tree, and write a
    // TWO-PARENT commit. Those two parents are exactly what makes the
    // history a DAG rather than a straight line.
    for (auto& [name, blob] : merged) writeFile(name, loadObject(blob));
    writeIndex(merged);
    std::string treeHash = buildTreeFromIndex(merged);
    std::string mergeCommit = writeCommit(
        treeHash, { ours, theirs },
        "Merge branch '" + otherBranch + "' into " + currentBranch());
    updateCurrentBranch(mergeCommit);

    std::cout << "Merged '" << otherBranch << "' -> " << currentBranch()
              << " (" << mergeCommit.substr(0, 7) << ")\n";
    return 0;
}

// ---- status: compare working dir vs staging vs last commit ----------------
static int cmd_status() {
    if (!repoExists()) { std::cerr << "Not a mygit repo.\n"; return 1; }
    std::cout << "On branch " << currentBranch() << "\n";

    auto idx  = readIndex();
    auto head = readTree(parseCommit(headCommit()).tree);

    std::cout << "Staged (differs from last commit):\n";
    for (auto& [name, hash] : idx) {
        if (!head.count(name) || head[name] != hash)
            std::cout << "  " << name << "\n";
    }

    std::cout << "Modified (working dir differs from staged):\n";
    for (auto& [name, hash] : idx) {
        if (fs::exists(name) && sha1_hex(readFile(name)) != hash)
            std::cout << "  " << name << "\n";
    }
    return 0;
}

// ===========================================================================
// main — dispatch the sub-command
// ===========================================================================
static void usage() {
    std::cout <<
      "usage:\n"
      "  mygit init\n"
      "  mygit add <file>\n"
      "  mygit commit -m \"message\"\n"
      "  mygit log\n"
      "  mygit branch <name>\n"
      "  mygit checkout <branch>\n"
      "  mygit merge <branch>\n"
      "  mygit status\n";
}

int main(int argc, char** argv) {
    if (argc < 2) { usage(); return 1; }
    std::string cmd = argv[1];

    if (cmd == "init")   return cmd_init();
    if (cmd == "add")    { if (argc < 3) { usage(); return 1; } return cmd_add(argv[2]); }
    if (cmd == "commit") {
        // Expect: commit -m "message"
        if (argc < 4 || std::string(argv[2]) != "-m") { usage(); return 1; }
        return cmd_commit(argv[3]);
    }
    if (cmd == "log")      return cmd_log();
    if (cmd == "branch")   { if (argc < 3) { usage(); return 1; } return cmd_branch(argv[2]); }
    if (cmd == "checkout") { if (argc < 3) { usage(); return 1; } return cmd_checkout(argv[2]); }
    if (cmd == "merge")    { if (argc < 3) { usage(); return 1; } return cmd_merge(argv[2]); }
    if (cmd == "status")   return cmd_status();

    usage();
    return 1;
}
