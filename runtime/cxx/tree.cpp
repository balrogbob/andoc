// Red-black tree stepping and balancing.
#include <__ac/tree.h>

namespace std { inline namespace __ac { namespace __detail {

__tree_base* __tree_next(__tree_base* n) noexcept {
  if (n->right) {
    n = n->right;
    while (n->left)
      n = n->left;
    return n;
  }
  __tree_base* p = n->parent;
  while (n == p->right) {
    n = p;
    p = p->parent;
  }
  // From the last node the climb ends at the header, past the root.
  return n->right != p ? p : n;
}

__tree_base* __tree_prev(__tree_base* n) noexcept {
  if (n->red && n->parent && n->parent->parent == n)
    return n->right;  // the header
  if (!n->parent)
    return n->right;  // the header of an empty tree
  if (n->left) {
    n = n->left;
    while (n->right)
      n = n->right;
    return n;
  }
  __tree_base* p = n->parent;
  while (n == p->left) {
    n = p;
    p = p->parent;
  }
  return p;
}

namespace {

// Puts `with` where n hangs.
void replace(__tree_base* n, __tree_base* with, __tree_base& header) {
  if (header.parent == n)
    header.parent = with;
  else if (n->parent->left == n)
    n->parent->left = with;
  else
    n->parent->right = with;
}

void rotate_left(__tree_base* n, __tree_base& header) {
  __tree_base* r = n->right;
  n->right = r->left;
  if (r->left)
    r->left->parent = n;
  r->parent = n->parent;
  replace(n, r, header);
  r->left = n;
  n->parent = r;
}

void rotate_right(__tree_base* n, __tree_base& header) {
  __tree_base* l = n->left;
  n->left = l->right;
  if (l->right)
    l->right->parent = n;
  l->parent = n->parent;
  replace(n, l, header);
  l->right = n;
  n->parent = l;
}

bool is_red(const __tree_base* n) { return n && n->red; }

}

void __tree_link(__tree_base* n, __tree_base* p, bool left, __tree_base& header) noexcept {
  n->parent = p;
  n->left = n->right = nullptr;
  n->red = true;
  if (p == &header) {
    header.parent = header.left = header.right = n;
  } else if (left) {
    p->left = n;
    if (p == header.left)
      header.left = n;
  } else {
    p->right = n;
    if (p == header.right)
      header.right = n;
  }
  while (n != header.parent && n->parent->red) {
    __tree_base* parent = n->parent;
    __tree_base* grand = parent->parent;
    bool on_left = parent == grand->left;
    __tree_base* uncle = on_left ? grand->right : grand->left;
    if (is_red(uncle)) {
      parent->red = uncle->red = false;
      grand->red = true;
      n = grand;
      continue;
    }
    if (n == (on_left ? parent->right : parent->left)) {
      on_left ? rotate_left(parent, header) : rotate_right(parent, header);
      parent = n;
    }
    parent->red = false;
    grand->red = true;
    on_left ? rotate_right(grand, header) : rotate_left(grand, header);
    break;
  }
  header.parent->red = false;
}

void __tree_unlink(__tree_base* n, __tree_base& header) noexcept {
  if (header.left == n)
    header.left = __tree_next(n);
  if (header.right == n)
    header.right = header.parent == n && !n->left ? &header : __tree_prev(n);

  __tree_base* child;   // takes the place of the node that leaves its level
  __tree_base* parent;  // of child
  bool removed_red = n->red;
  if (!n->left || !n->right) {
    child = n->left ? n->left : n->right;
    parent = n->parent;
    replace(n, child, header);
    if (child)
      child->parent = parent;
  } else {
    // The successor moves into n's place and takes its color.
    __tree_base* s = n->right;
    while (s->left)
      s = s->left;
    removed_red = s->red;
    child = s->right;
    if (s->parent == n) {
      parent = s;
    } else {
      parent = s->parent;
      parent->left = child;
      if (child)
        child->parent = parent;
      s->right = n->right;
      s->right->parent = s;
    }
    replace(n, s, header);
    s->parent = n->parent;
    s->left = n->left;
    s->left->parent = s;
    s->red = n->red;
  }
  if (!header.parent) {
    header.left = header.right = &header;
    return;
  }
  if (removed_red)
    return;
  // child's side is one black node short.
  while (child != header.parent && !is_red(child)) {
    bool on_left = child == parent->left;
    __tree_base* sibling = on_left ? parent->right : parent->left;
    if (sibling->red) {
      sibling->red = false;
      parent->red = true;
      on_left ? rotate_left(parent, header) : rotate_right(parent, header);
      sibling = on_left ? parent->right : parent->left;
    }
    __tree_base* near = on_left ? sibling->left : sibling->right;
    __tree_base* far = on_left ? sibling->right : sibling->left;
    if (!is_red(near) && !is_red(far)) {
      sibling->red = true;
      child = parent;
      parent = child->parent;
      continue;
    }
    if (!is_red(far)) {
      near->red = false;
      sibling->red = true;
      on_left ? rotate_right(sibling, header) : rotate_left(sibling, header);
      far = sibling;
      sibling = near;
    }
    sibling->red = parent->red;
    parent->red = false;
    far->red = false;
    on_left ? rotate_left(parent, header) : rotate_right(parent, header);
    child = header.parent;
    break;
  }
  if (child)
    child->red = false;
}

}}}
