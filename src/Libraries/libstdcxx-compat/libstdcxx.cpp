// libstdcxx.cpp - what programs built against the old C++ library take from it beside the C++ runtime
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// The old headers inline nearly everything and leave the list and tree linking to the library. The runtime (new, delete,
// exceptions, type info) is libc++abi's, which the library passes on. A tree's header node has the root as its parent
// and the leftmost and rightmost nodes as its children, and is red so that it differs from the root.

namespace std {

struct _List_node_base {
    _List_node_base *next, *prev;
    void hook(_List_node_base *position);
    void unhook();
};

void _List_node_base::hook(_List_node_base *position)
{
    next = position;
    prev = position->prev;
    position->prev->next = this;
    position->prev = this;
}

void _List_node_base::unhook()
{
    prev->next = next;
    next->prev = prev;
}

enum _Rb_tree_color { red = 0, black = 1 };

struct _Rb_tree_node_base {
    _Rb_tree_color color;
    _Rb_tree_node_base *parent, *left, *right;
};

typedef _Rb_tree_node_base Node;

Node *_Rb_tree_increment(Node *x)
{
    if (x->right) {
        for (x = x->right; x->left; x = x->left)
            ;
        return x;
    }
    Node *up = x->parent;
    while (x == up->right) {
        x = up;
        up = up->parent;
    }
    // from the root of a tree with nothing on its right, x is already the header
    return x->right != up ? up : x;
}

const Node *_Rb_tree_increment(const Node *x)
{
    return _Rb_tree_increment(const_cast<Node *>(x));
}

Node *_Rb_tree_decrement(Node *x)
{
    if (x->color == red && x->parent && x->parent->parent == x)
        return x->right;
    if (x->left) {
        for (x = x->left; x->right; x = x->right)
            ;
        return x;
    }
    Node *up = x->parent;
    while (x == up->left) {
        x = up;
        up = up->parent;
    }
    return up;
}

const Node *_Rb_tree_decrement(const Node *x)
{
    return _Rb_tree_decrement(const_cast<Node *>(x));
}

// puts to where from hangs, below from's parent or as the root
static void replace(Node *from, Node *to, Node *&root)
{
    if (from == root)
        root = to;
    else if (from == from->parent->left)
        from->parent->left = to;
    else
        from->parent->right = to;
}

static void rotateLeft(Node *x, Node *&root)
{
    Node *y = x->right;

    x->right = y->left;
    if (y->left)
        y->left->parent = x;
    y->parent = x->parent;
    replace(x, y, root);
    y->left = x;
    x->parent = y;
}

static void rotateRight(Node *x, Node *&root)
{
    Node *y = x->left;

    x->left = y->right;
    if (y->right)
        y->right->parent = x;
    y->parent = x->parent;
    replace(x, y, root);
    y->right = x;
    x->parent = y;
}

void _Rb_tree_insert_and_rebalance(const bool left, Node *x, Node *up, Node &header)
{
    Node *&root = header.parent;

    x->parent = up;
    x->left = x->right = 0;
    x->color = red;
    // below the header itself this also sets the root's place: left is true for the first node
    if (left) {
        up->left = x;
        if (up == &header) {
            header.parent = x;
            header.right = x;
        } else if (up == header.left)
            header.left = x;
    } else {
        up->right = x;
        if (up == header.right)
            header.right = x;
    }

    while (x != root && x->parent->color == red) {
        Node *grand = x->parent->parent;
        bool onLeft = x->parent == grand->left;
        Node *uncle = onLeft ? grand->right : grand->left;

        if (uncle && uncle->color == red) {
            x->parent->color = uncle->color = black;
            grand->color = red;
            x = grand;
            continue;
        }
        if (onLeft) {
            if (x == x->parent->right) {
                x = x->parent;
                rotateLeft(x, root);
            }
            x->parent->color = black;
            grand->color = red;
            rotateRight(grand, root);
        } else {
            if (x == x->parent->left) {
                x = x->parent;
                rotateRight(x, root);
            }
            x->parent->color = black;
            grand->color = red;
            rotateLeft(grand, root);
        }
    }
    root->color = black;
}

Node *_Rb_tree_rebalance_for_erase(Node *const z, Node &header)
{
    Node *&root = header.parent;
    Node *x, *up;
    _Rb_tree_color removed = z->color;

    if (z->left && z->right) {
        // the next node takes z's place and colour
        Node *y = z->right;

        while (y->left)
            y = y->left;
        removed = y->color;
        x = y->right;
        if (y->parent == z) {
            up = y;
        } else {
            up = y->parent;
            up->left = x;
            if (x)
                x->parent = up;
            y->right = z->right;
            y->right->parent = y;
        }
        replace(z, y, root);
        y->parent = z->parent;
        y->left = z->left;
        y->left->parent = y;
        y->color = z->color;
    } else {
        x = z->left ? z->left : z->right;
        up = z->parent;
        if (z == header.left) {
            Node *first = x;

            while (first && first->left)
                first = first->left;
            header.left = first ? first : up;
        }
        if (z == header.right) {
            Node *last = x;

            while (last && last->right)
                last = last->right;
            header.right = last ? last : up;
        }
        replace(z, x, root);
        if (x)
            x->parent = up;
    }

    if (removed == red)
        return z;
    while (x != root && (!x || x->color == black)) {
        bool onLeft = x == up->left;
        Node *other = onLeft ? up->right : up->left;

        if (other->color == red) {
            other->color = black;
            up->color = red;
            if (onLeft)
                rotateLeft(up, root);
            else
                rotateRight(up, root);
            other = onLeft ? up->right : up->left;
        }
        Node *nearer = onLeft ? other->left : other->right;
        Node *farther = onLeft ? other->right : other->left;

        if ((!nearer || nearer->color == black) && (!farther || farther->color == black)) {
            other->color = red;
            x = up;
            up = up->parent;
            continue;
        }
        if (!farther || farther->color == black) {
            nearer->color = black;
            other->color = red;
            if (onLeft)
                rotateRight(other, root);
            else
                rotateLeft(other, root);
            other = onLeft ? up->right : up->left;
            farther = onLeft ? other->right : other->left;
        }
        other->color = up->color;
        up->color = black;
        farther->color = black;
        if (onLeft)
            rotateLeft(up, root);
        else
            rotateRight(up, root);
        x = root;
        break;
    }
    if (x)
        x->color = black;
    return z;
}

}
