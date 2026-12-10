#pragma once

#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

// Decoding helpers for the frozen WorldService v1 wire format.
//
// QtDBus only auto-converts the outermost container of a reply/signal. Values
// nested inside a{sv}/av arrive as raw QDBusArgument and must be streamed
// explicitly. The same pattern is proven in tests/worldservice-client-cpp.cpp;
// it is centralised here so both the QML client and tests share one decoder.
namespace gc {

// Decodes an `aa{sv}` value (an array of objects) into a QVariantList of
// QVariantMap. Accepts either an already-converted QVariantList (whose
// elements may still be QDBusArgument) or a raw QDBusArgument array.
QVariantList decodeObjectArray(const QVariant &value);

// Decodes a single `a{sv}` value into a QVariantMap.
QVariantMap decodeObjectMap(const QVariant &value);

} // namespace gc
