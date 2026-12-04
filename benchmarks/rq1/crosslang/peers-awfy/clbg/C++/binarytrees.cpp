// binary-trees: the CLBG workload, single-threaded, with no dependency beyond the standard library.
//
// The official C and C++ programs on the pinned page allocate their trees from an Apache Portable
// Runtime pool, and this host has no APR headers, so this is the same workload written the plain way:
// a stretch tree one level deeper than the long-lived one, one line per depth from four upward in
// steps of two where the number of trees doubles as the depth falls, and the long-lived tree last.
// Each line's check is the node count of the trees on it, which is also what the reference prints.
//
// The size is the argument the page program reads: ./binarytrees 11

#include <cstdio>
#include <cstdlib>

struct Tree {
    Tree* left{nullptr};
    Tree* right{nullptr};
};

static Tree* bottom_up(int depth) {
    Tree* node = new Tree();
    if (depth > 0) {
        node->left = bottom_up(depth - 1);
        node->right = bottom_up(depth - 1);
    }
    return node;
}

static int check(const Tree* node) {
    if (node->left == nullptr) return 1;
    return 1 + check(node->left) + check(node->right);
}

static void release(const Tree* node) {
    if (node->left != nullptr) {
        release(node->left);
        release(node->right);
    }
    delete node;
}

int main(int argc, char** argv) {
    const int n = (argc == 2) ? std::atoi(argv[1]) : 20;
    const int min_depth = 4;
    const int max_depth = (min_depth + 2 > n) ? min_depth + 2 : n;
    const int stretch_depth = max_depth + 1;

    {
        Tree* stretch = bottom_up(stretch_depth);
        std::printf("stretch tree of depth %d\t check: %d\n", stretch_depth, check(stretch));
        release(stretch);
    }

    Tree* long_lived = bottom_up(max_depth);

    for (int depth = min_depth; depth <= max_depth; depth += 2) {
        const int iterations = 1 << (max_depth - depth + min_depth);
        int total = 0;
        for (int i = 0; i < iterations; i += 1) {
            Tree* tree = bottom_up(depth);
            total += check(tree);
            release(tree);
        }
        std::printf("%d\t trees of depth %d\t check: %d\n", iterations, depth, total);
    }

    std::printf("long lived tree of depth %d\t check: %d\n", max_depth, check(long_lived));
    release(long_lived);
    return 0;
}