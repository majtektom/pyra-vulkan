// Dynamiczne drzewo AABB: wstawianie z heurystyką powierzchni, usuwanie, obroty balansujące (jak w AVL).
#include "physics/aabb_tree.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace engine3d::physics {

namespace {
Vec3 vmin(const Vec3& a, const Vec3& b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
Vec3 vmax(const Vec3& a, const Vec3& b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
bool contains(const Vec3& lo, const Vec3& hi, const Vec3& l, const Vec3& h) {
    return lo.x <= l.x && lo.y <= l.y && lo.z <= l.z && hi.x >= h.x && hi.y >= h.y && hi.z >= h.z;
}
} // namespace

// Powierzchnia AABB - koszt zapytań rośnie z powierzchnią węzłów (heurystyka SAH).
float AabbTree::area(const Vec3& lo, const Vec3& hi) {
    const float x = hi.x - lo.x, y = hi.y - lo.y, z = hi.z - lo.z;
    return 2.0f * (x * y + y * z + z * x);
}

// Nowy węzeł drzewa: z listy wolnych (po usuniętych), inaczej na końcu tablicy - indeksy węzłów się nie zmieniają.
int AabbTree::allocate() {
    if (!free_.empty()) {
        const int n = free_.back();
        free_.pop_back();
        nodes_[n] = Node{};
        return n;
    }
    nodes_.push_back(Node{});
    return static_cast<int>(nodes_.size()) - 1;
}

// Oddaje węzeł na listę wolnych (height = -1 oznacza "węzeł nieużywany").
void AabbTree::release(int node) {
    nodes_[node].height = -1;
    free_.push_back(node);
}

// Puste drzewo (także szeroka kopia do zapytań).
void AabbTree::clear() {
    nodes_.clear();
    free_.clear();
    root_ = -1;
    leaves_ = 0;
    wide_.clear();
    wideDirty_ = true;
}

int AabbTree::insert(const Vec3& lo, const Vec3& hi, int userData, float margin) {
    const int leaf = allocate();
    const Vec3 m{margin, margin, margin};
    nodes_[leaf].lo = lo - m;
    nodes_[leaf].hi = hi + m;
    nodes_[leaf].user = userData;
    nodes_[leaf].height = 0;
    insertLeaf(leaf);
    ++leaves_;
    wideDirty_ = true;
    return leaf;
}

// Usuwa liść ciała z drzewa; szeroka kopia jest odtąd nieaktualna (zapytania idą drzewem binarnym do prepareQueries).
void AabbTree::remove(int proxy) {
    if (proxy < 0 || proxy >= static_cast<int>(nodes_.size()) || nodes_[proxy].height < 0) return;
    removeLeaf(proxy);
    release(proxy);
    --leaves_;
    wideDirty_ = true;
}

bool AabbTree::move(int proxy, const Vec3& lo, const Vec3& hi, float margin, const Vec3& displacement) {
    if (contains(nodes_[proxy].lo, nodes_[proxy].hi, lo, hi)) return false;
    removeLeaf(proxy);
    const Vec3 m{margin, margin, margin};
    Vec3 l = lo - m, h = hi + m;
    // Zapas także w kierunku ruchu: szybkie ciało rzadziej wychodzi poza gruby AABB.
    const Vec3 d = displacement * 2.0f;
    (d.x < 0.0f ? l.x : h.x) += d.x;
    (d.y < 0.0f ? l.y : h.y) += d.y;
    (d.z < 0.0f ? l.z : h.z) += d.z;
    nodes_[proxy].lo = l;
    nodes_[proxy].hi = h;
    insertLeaf(proxy);
    wideDirty_ = true;
    return true;
}

// Wstawianie: schodzimy od korzenia, w każdym węźle wybierając tańszą z trzech możliwości - nowe rodzeństwo
// tego węzła albo zejście do lewego / prawego dziecka. Koszt = powierzchnia nowego rodzica + przyrost
// powierzchni wszystkich przodków (które się powiększą).
void AabbTree::insertLeaf(int leaf) {
    if (root_ < 0) {
        root_ = leaf;
        nodes_[leaf].parent = -1;
        return;
    }
    const Vec3 lo = nodes_[leaf].lo, hi = nodes_[leaf].hi;
    int index = root_;
    while (!nodes_[index].leaf()) {
        const Node& n = nodes_[index];
        const float a = area(n.lo, n.hi);
        const float combined = area(vmin(n.lo, lo), vmax(n.hi, hi));
        const float cost = 2.0f * combined;                 // nowy rodzic dla tego węzła i liścia
        const float inheritance = 2.0f * (combined - a);    // przodkowie urosną o tyle
        auto childCost = [&](int c) {
            const Node& ch = nodes_[c];
            const float grown = area(vmin(ch.lo, lo), vmax(ch.hi, hi));
            return ch.leaf() ? grown + inheritance : grown - area(ch.lo, ch.hi) + inheritance;
        };
        const float costLeft = childCost(n.left), costRight = childCost(n.right);
        if (cost < costLeft && cost < costRight) break;
        index = costLeft < costRight ? n.left : n.right;
    }
    // Nowy rodzic dla rodzeństwa (index) i liścia.
    const int sibling = index;
    const int oldParent = nodes_[sibling].parent;
    const int parent = allocate();
    nodes_[parent].parent = oldParent;
    nodes_[parent].lo = vmin(nodes_[sibling].lo, lo);
    nodes_[parent].hi = vmax(nodes_[sibling].hi, hi);
    nodes_[parent].height = nodes_[sibling].height + 1;
    nodes_[parent].left = sibling;
    nodes_[parent].right = leaf;
    nodes_[sibling].parent = parent;
    nodes_[leaf].parent = parent;
    if (oldParent < 0) {
        root_ = parent;
    } else if (nodes_[oldParent].left == sibling) {
        nodes_[oldParent].left = parent;
    } else {
        nodes_[oldParent].right = parent;
    }
    refit(nodes_[leaf].parent);
}

// Wyjęcie liścia: jego rodzic znika, a rodzeństwo zajmuje miejsce rodzica; pudełka przodków się kurczą (refit).
void AabbTree::removeLeaf(int leaf) {
    if (leaf == root_) {
        root_ = -1;
        return;
    }
    const int parent = nodes_[leaf].parent;
    const int grand = nodes_[parent].parent;
    const int sibling = nodes_[parent].left == leaf ? nodes_[parent].right : nodes_[parent].left;
    if (grand >= 0) {
        // Rodzeństwo zajmuje miejsce rodzica.
        (nodes_[grand].left == parent ? nodes_[grand].left : nodes_[grand].right) = sibling;
        nodes_[sibling].parent = grand;
        release(parent);
        refit(grand);
    } else {
        root_ = sibling;
        nodes_[sibling].parent = -1;
        release(parent);
    }
}

void AabbTree::refit(int node) {
    while (node >= 0) {
        node = balance(node);
        Node& n = nodes_[node];
        const Node& l = nodes_[n.left];
        const Node& r = nodes_[n.right];
        n.height = 1 + std::max(l.height, r.height);
        n.lo = vmin(l.lo, r.lo);
        n.hi = vmax(l.hi, r.hi);
        node = n.parent;
    }
}

// Obrót w węźle a, gdy wysokości dzieci różnią się o więcej niż 1 (jak w drzewie AVL): wyższe dziecko
// zajmuje miejsce a, a a staje się jego dzieckiem. Zwraca węzeł, który jest teraz w miejscu a.
int AabbTree::balance(int iA) {
    Node& A = nodes_[iA];
    if (A.leaf() || A.height < 2) return iA;
    const int iB = A.left, iC = A.right;
    const int diff = nodes_[iC].height - nodes_[iB].height;
    auto rotate = [&](int iUp, int iStay) {
        // iUp (wyższe dziecko a) wędruje w górę; jego dzieci F, G - wyższe zostaje pod iUp, niższe idzie do a.
        Node& up = nodes_[iUp];
        const int iF = up.left, iG = up.right;
        up.left = iA;
        up.parent = nodes_[iA].parent;
        nodes_[iA].parent = iUp;
        if (up.parent >= 0) {
            (nodes_[up.parent].left == iA ? nodes_[up.parent].left : nodes_[up.parent].right) = iUp;
        } else {
            root_ = iUp;
        }
        const bool fHigher = nodes_[iF].height > nodes_[iG].height;
        const int keep = fHigher ? iF : iG, give = fHigher ? iG : iF;
        up.right = keep;
        (nodes_[iA].left == iUp ? nodes_[iA].left : nodes_[iA].right) = give;
        nodes_[give].parent = iA;
        Node& a = nodes_[iA];
        a.lo = vmin(nodes_[iStay].lo, nodes_[give].lo);
        a.hi = vmax(nodes_[iStay].hi, nodes_[give].hi);
        a.height = 1 + std::max(nodes_[iStay].height, nodes_[give].height);
        Node& u = nodes_[iUp];
        u.lo = vmin(a.lo, nodes_[keep].lo);
        u.hi = vmax(a.hi, nodes_[keep].hi);
        u.height = 1 + std::max(a.height, nodes_[keep].height);
        return iUp;
    };
    if (diff > 1) return rotate(iC, iB);
    if (diff < -1) return rotate(iB, iC);
    return iA;
}

void AabbTree::prepareQueries() {
    if (!wideDirty_) return;
    buildWide();
    wideDirty_ = false;
}

// Spłaszczenie drzewa binarnego do 4-kierunkowego: węzeł szeroki zbiera do 4 potomków węzła binarnego - zaczyna
// od jego dwojga dzieci i rozwija to wewnętrzne, które ma największą powierzchnię (największą szansę trafienia),
// aż będzie ich 4 albo zostaną same liście. Pudła potomków są już w drzewie binarnym - nic nie liczymy od nowa,
// więc wynik zapytań jest identyczny, zmienia się tylko kolejność, w jakiej je odwiedzamy.
void AabbTree::buildWide() {
    wide_.clear();
    if (root_ < 0) return;
    wide_.reserve(static_cast<size_t>(leaves_ / 2 + 1));
    struct Work {
        int binary;   // węzeł binarny, którego potomków zbiera węzeł szeroki
        int wide;
    };
    std::vector<Work> work;
    work.push_back({root_, 0});
    wide_.emplace_back();
    const float inf = std::numeric_limits<float>::infinity();
    while (!work.empty()) {
        const Work job = work.back();
        work.pop_back();
        int slots[4];
        int count = 0;
        const Node& b = nodes_[job.binary];
        if (b.leaf()) {
            slots[count++] = job.binary;   // drzewo z jednym liściem: korzeń jest liściem
        } else {
            slots[count++] = b.left;
            slots[count++] = b.right;
        }
        while (count < 4) {
            int best = -1;
            float bestArea = -1.0f;
            for (int k = 0; k < count; ++k) {
                const Node& n = nodes_[slots[k]];
                if (n.leaf()) continue;
                const float a = area(n.lo, n.hi);
                if (a > bestArea) {
                    bestArea = a;
                    best = k;
                }
            }
            if (best < 0) break;
            // Rozwinięcie w miejscu: [.., X, ..] -> [.., X.left, X.right, ..] - zachowuje kolejność lewo-prawo.
            const Node& n = nodes_[slots[best]];
            for (int k = count; k > best + 1; --k) slots[k] = slots[k - 1];
            slots[best + 1] = n.right;
            slots[best] = n.left;
            ++count;
        }
        for (int k = 0; k < 4; ++k) {
            WideNode& w = wide_[static_cast<size_t>(job.wide)];
            if (k >= count) {
                w.loX[k] = w.loY[k] = w.loZ[k] = inf;
                w.hiX[k] = w.hiY[k] = w.hiZ[k] = -inf;
                w.child[k] = kEmptyChild;
                w.user[k] = -1;
                continue;
            }
            const Node& n = nodes_[slots[k]];
            w.loX[k] = n.lo.x;
            w.loY[k] = n.lo.y;
            w.loZ[k] = n.lo.z;
            w.hiX[k] = n.hi.x;
            w.hiY[k] = n.hi.y;
            w.hiZ[k] = n.hi.z;
            if (n.leaf()) {
                w.child[k] = kLeafChild;
                w.user[k] = n.user;
            } else {
                const int child = static_cast<int>(wide_.size());
                w.child[k] = child;
                w.user[k] = -1;
                work.push_back({slots[k], child});
                wide_.emplace_back();   // uwaga: unieważnia referencję w - dlatego bierzemy ją na nowo w każdej pętli
            }
        }
    }
}

} // namespace engine3d::physics
