// A unit whose kind dispatches are known by hand: six switches over `GCNodeKind`, and the arms written
// out below. The census must count six switches and thirteen arms here -- if it answers fewer, it is
// reading part of the file; if it answers more, it is counting switches this file does not write.
//
// The seven other enum switches in the tree are not written here: every switch below dispatches on
// `GCNodeKind`, so "six switches" and "six kind dispatches" are the same six, and the number the
// second self-test asserts is not ambiguous.
enum class GCNodeKind : int {
    Data = 0,
    Port = 1,
    Brch = 6,
    Call = 8,
    Bind = 9,
    Func = 10,
    Oper = 11,
    Gate = 13,
    Loop = 15,
    Each = 16,
    Dead = 255,
};

struct Node {
    GCNodeKind kind = GCNodeKind::Data;
    int slot = 0;
};

// Six switches, thirteen arms: 2 + 3 + 1 + 4 + 2 + 1.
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
    case GCNodeKind::Call:
        return 2;
    case GCNodeKind::Bind:
        return 3;
    default:
        return 0;
    }
}

int three(Node* node) {
    switch (node->kind) {
    case GCNodeKind::Func:
        return 1;
    default:
        return 0;
    }
}

int four(Node* node) {
    switch (node->kind) {
    case GCNodeKind::Oper:
        return 1;
    case GCNodeKind::Gate:
        return 2;
    case GCNodeKind::Loop:
        return 3;
    case GCNodeKind::Each:
        return 4;
    default:
        return 0;
    }
}

int five(Node* node) {
    switch (node->kind) {
    case GCNodeKind::Dead:
        return 1;
    case GCNodeKind::Data:
        return 2;
    default:
        return 0;
    }
}

int six(Node* node) {
    switch (node->kind) {
    case GCNodeKind::Port:
        node->slot = 1;
        break;
    }
    return node->slot;
}

int total(Node* node) { return one(node) + two(node) + three(node) + four(node) + five(node); }
