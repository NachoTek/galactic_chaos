#include "dbusdecode.h"

#include <QDBusArgument>
#include <QDBusVariant>

namespace gc {

QVariantMap decodeObjectMap(const QVariant &value)
{
    if (value.metaType().id() == qMetaTypeId<QDBusArgument>()) {
        const QDBusArgument arg = value.value<QDBusArgument>();
        QVariantMap map;
        arg >> map;
        return map;
    }
    return value.toMap();
}

QVariantList decodeObjectArray(const QVariant &value)
{
    QVariantList out;

    if (value.metaType().id() == qMetaTypeId<QDBusArgument>()) {
        QDBusArgument array = value.value<QDBusArgument>();
        // Some call sites receive the array still wrapped in a variant.
        if (array.currentType() == QDBusArgument::VariantType) {
            QDBusVariant wrap;
            array >> wrap;
            return decodeObjectArray(wrap.variant());
        }
        array.beginArray();
        while (!array.atEnd()) {
            QDBusVariant wrap;
            array >> wrap;
            out.append(decodeObjectMap(wrap.variant()));
        }
        // Do not call endArray(): this argument is a read-only copy taken from
        // an async D-Bus message, and endArray() would try to write to it (Qt
        // warns "write from a read-only object"). Reading is complete here.
        return out;
    }

    const QVariantList list = value.toList();
    out.reserve(list.size());
    for (const QVariant &element : list) {
        out.append(decodeObjectMap(element));
    }
    return out;
}

} // namespace gc
