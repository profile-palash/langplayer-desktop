#include "mpvnode.h"

#include <QVariantList>
#include <QVariantMap>

namespace MpvNode {

QVariant toVariant(const mpv_node *node)
{
    if (!node)
        return {};
    switch (node->format) {
    case MPV_FORMAT_STRING:
        return QString::fromUtf8(node->u.string);
    case MPV_FORMAT_FLAG:
        return bool(node->u.flag);
    case MPV_FORMAT_INT64:
        return qlonglong(node->u.int64);
    case MPV_FORMAT_DOUBLE:
        return node->u.double_;
    case MPV_FORMAT_NODE_ARRAY: {
        QVariantList list;
        const mpv_node_list *l = node->u.list;
        for (int i = 0; l && i < l->num; ++i)
            list << toVariant(&l->values[i]);
        return list;
    }
    case MPV_FORMAT_NODE_MAP: {
        QVariantMap map;
        const mpv_node_list *l = node->u.list;
        for (int i = 0; l && i < l->num; ++i)
            map.insert(QString::fromUtf8(l->keys[i]), toVariant(&l->values[i]));
        return map;
    }
    default:
        return {};
    }
}

Builder::Builder(const QVariant &value)
{
    fill(&m_root, value);
}

void Builder::fill(mpv_node *dst, const QVariant &v)
{
    switch (v.typeId()) {
    case QMetaType::Bool:
        dst->format = MPV_FORMAT_FLAG;
        dst->u.flag = v.toBool() ? 1 : 0;
        return;
    case QMetaType::Int:
    case QMetaType::LongLong:
    case QMetaType::UInt:
    case QMetaType::ULongLong:
        dst->format = MPV_FORMAT_INT64;
        dst->u.int64 = v.toLongLong();
        return;
    case QMetaType::Double:
    case QMetaType::Float:
        dst->format = MPV_FORMAT_DOUBLE;
        dst->u.double_ = v.toDouble();
        return;
    case QMetaType::QVariantList:
    case QMetaType::QStringList: {
        const QVariantList list = v.toList();
        m_nodeArrays.emplace_back(list.size());
        auto &values = m_nodeArrays.back();
        for (int i = 0; i < list.size(); ++i)
            fill(&values[i], list[i]);
        m_lists.push_back({int(list.size()), values.data(), nullptr});
        dst->format = MPV_FORMAT_NODE_ARRAY;
        dst->u.list = &m_lists.back();
        return;
    }
    case QMetaType::QVariantMap: {
        const QVariantMap map = v.toMap();
        m_nodeArrays.emplace_back(map.size());
        m_keyArrays.emplace_back(map.size());
        auto &values = m_nodeArrays.back();
        auto &keys = m_keyArrays.back();
        int i = 0;
        for (auto it = map.cbegin(); it != map.cend(); ++it, ++i) {
            m_strings.push_back(it.key().toUtf8());
            keys[i] = m_strings.back().data();
            fill(&values[i], it.value());
        }
        m_lists.push_back({int(map.size()), values.data(), keys.data()});
        dst->format = MPV_FORMAT_NODE_MAP;
        dst->u.list = &m_lists.back();
        return;
    }
    default:
        m_strings.push_back(v.toString().toUtf8());
        dst->format = MPV_FORMAT_STRING;
        dst->u.string = m_strings.back().data();
        return;
    }
}

} // namespace MpvNode
