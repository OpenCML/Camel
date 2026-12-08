// A unit whose parse does not finish: `broken` below is a syntax error, and the compiler recovers from
// it and hands back the AST it built up to that point. Two switches over `GCNodeKind` are written
// above it and none below, so a reader that answers from the part it got says two -- and two is the
// number this file makes wrong on purpose: a census may report what it read, never what it could not.
enum class GCNodeKind : int {
    Data = 0,
    Port = 1,
    Brch = 6,
};

struct Node {
    GCNodeKind kind = GCNodeKind::Data;
    int slot = 0;
};

int one(Node* node) {
    switch (node->kind) {
    case GCNodeKind::Data:
        return 1;
    case GCNodeKind::Port:
        return 2;
    default:
        return 0;
    }
}

int two(Node* node) {
    switch (node->kind) {
    case GCNodeKind::Brch:
        return 1;
    default:
        return 0;
    }
}

int broken( { return 0; }
