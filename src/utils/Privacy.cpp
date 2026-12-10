// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include "Privacy.h"

#include <QObject>
#include <QRegularExpression>

#include "utils/config.h"

namespace privacy {

bool amountsHidden() {
    return conf()->get(Config::hideBalance).toBool();
}

void setAmountsHidden(bool hidden) {
    conf()->set(Config::hideBalance, hidden);
}

QString amount(const QString &number) {
    return amountsHidden() ? mask : number;
}

QString text(const QString &formatted) {
    if (!amountsHidden()) {
        return formatted;
    }
    // A number, not a digit inside a name ("USD₮0"): after a letter, left alone.
    static const QRegularExpression number(QStringLiteral("(?<![\\p{L}₮])[+-]?\\d[\\d.,]*"));
    QString out = formatted;
    out.replace(number, mask);
    return out;
}

void onChange(QObject *context, std::function<void()> refresh) {
    QObject::connect(conf(), &Config::changed, context, [refresh](Config::ConfigKey key) {
        if (key == Config::hideBalance) refresh();
    });
}

}
