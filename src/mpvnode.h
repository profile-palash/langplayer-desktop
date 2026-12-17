#pragma once

#include <QVariant>

#include <mpv/client.h>

#include <deque>
#include <vector>

namespace MpvNode {

QVariant toVariant(const mpv_node *node);

// Owns the memory behind an mpv_node built from a QVariant (bool, number, string, list, map).
class Builder
{
public:
    explicit Builder(const QVariant &value);
    Builder(const Builder &) = delete;
    Builder &operator=(const Builder &) = delete;
    mpv_node *node() { return &m_root; }

private:
    void fill(mpv_node *dst, const QVariant &v);
    mpv_node m_root{};
    std::deque<std::vector<mpv_node>> m_nodeArrays;
    std::deque<std::vector<char *>> m_keyArrays;
    // deques: push_back never moves existing elements, so pointers into them stay valid.
    std::deque<mpv_node_list> m_lists;
    std::deque<QByteArray> m_strings;
};

} // namespace MpvNode
