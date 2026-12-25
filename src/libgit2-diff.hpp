#pragma once

#include <git2.h>

#include <functional>
#include <memory>
#include <string>
#include <system_error>

namespace git2util {

struct RepositoryDeleter {
    void operator()(git_repository *repo) const { git_repository_free(repo); }
};
struct CommitDeleter {
    void operator()(git_commit *commit) const { git_commit_free(commit); }
};
struct TreeDeleter {
    void operator()(git_tree *tree) const { git_tree_free(tree); }
};
struct DiffDeleter {
    void operator()(git_diff *diff) const { git_diff_free(diff); }
};

using RepositoryPtr = std::unique_ptr<git_repository, RepositoryDeleter>;
using CommitPtr = std::unique_ptr<git_commit, CommitDeleter>;
using TreePtr = std::unique_ptr<git_tree, TreeDeleter>;
using DiffPtr = std::unique_ptr<git_diff, DiffDeleter>;

inline RepositoryPtr openRepository(const std::string &root) {
    git_repository *repo = nullptr;
    if (git_repository_open(&repo, root.c_str()) != 0) {
        return RepositoryPtr(nullptr);
    }
    return RepositoryPtr(repo);
}

inline bool resolveCommit(git_repository *repo, const std::string &spec,
                          git_oid &oid) {
    git_object *object = nullptr;
    if (git_revparse_single(&object, repo, spec.c_str()) != 0) {
        return false;
    }
    const bool isCommit = git_object_type(object) == GIT_OBJECT_COMMIT;
    if (isCommit) {
        git_oid_cpy(&oid, git_object_id(object));
    }
    git_object_free(object);
    return isCommit;
}

inline std::string oidHex(const git_oid &oid) {
    char buffer[GIT_OID_HEXSZ + 1];
    git_oid_tostr(buffer, sizeof(buffer), &oid);
    return buffer;
}

inline bool resolveCommitHex(git_repository *repo, const std::string &spec,
                             std::string &hex) {
    git_oid oid;
    if (!resolveCommit(repo, spec, oid)) {
        return false;
    }
    hex = oidHex(oid);
    return true;
}

inline CommitPtr lookupCommit(git_repository *repo, const git_oid &oid) {
    git_commit *commit = nullptr;
    if (git_commit_lookup(&commit, repo, &oid) != 0) {
        return CommitPtr(nullptr);
    }
    return CommitPtr(commit);
}

inline TreePtr commitTree(git_commit *commit) {
    git_tree *tree = nullptr;
    if (git_commit_tree(&tree, commit) != 0) {
        return TreePtr(nullptr);
    }
    return TreePtr(tree);
}

inline bool diffTrees(
    git_repository *repo, const git_oid &oldOid, const git_oid &newOid,
    const std::function<void(const std::string &)> &onPath) {
    CommitPtr oldCommit = lookupCommit(repo, oldOid);
    CommitPtr newCommit = lookupCommit(repo, newOid);
    if (!oldCommit || !newCommit) {
        return false;
    }
    TreePtr oldTree = commitTree(oldCommit.get());
    TreePtr newTree = commitTree(newCommit.get());
    if (!oldTree || !newTree) {
        return false;
    }

    git_diff *rawDiff = nullptr;
    if (git_diff_tree_to_tree(&rawDiff, repo, oldTree.get(), newTree.get(),
                              nullptr) != 0) {
        return false;
    }
    DiffPtr diff(rawDiff);
    const size_t count = git_diff_num_deltas(diff.get());
    for (size_t index = 0; index < count; ++index) {
        const git_diff_delta *delta = git_diff_get_delta(diff.get(), index);
        if (!delta) {
            continue;
        }
        const char *path = delta->new_file.path;
        if (!path || !*path) {
            path = delta->old_file.path;
        }
        if (path && *path) {
            onPath(std::string(path));
        }
    }
    return true;
}

inline bool diffMergeBase(
    git_repository *repo, const std::string &baseSpec,
    const std::string &headSpec,
    const std::function<void(const std::string &)> &onPath) {
    git_oid baseOid;
    git_oid headOid;
    if (!resolveCommit(repo, baseSpec, baseOid) ||
        !resolveCommit(repo, headSpec, headOid)) {
        return false;
    }
    git_oid mergeBaseOid;
    if (git_merge_base(&mergeBaseOid, repo, &baseOid, &headOid) != 0) {
        return false;
    }
    return diffTrees(repo, mergeBaseOid, headOid, onPath);
}

inline bool diffTwoDot(
    git_repository *repo, const std::string &baseSpec,
    const std::string &headSpec,
    const std::function<void(const std::string &)> &onPath) {
    git_oid baseOid;
    git_oid headOid;
    if (!resolveCommit(repo, baseSpec, baseOid) ||
        !resolveCommit(repo, headSpec, headOid)) {
        return false;
    }
    return diffTrees(repo, baseOid, headOid, onPath);
}

inline bool diffRanges(
    git_repository *repo, const std::string &baseSpec,
    const std::string &headSpec,
    const std::function<void(const std::string &)> &onPath) {
    if (!repo) {
        return false;
    }
    if (diffMergeBase(repo, baseSpec, headSpec, onPath)) {
        return true;
    }
    return diffTwoDot(repo, baseSpec, headSpec, onPath);
}

} // namespace git2util
