// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/condition_list.hpp"

#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace lvd::gui {

int ConditionList::add(const QString& condition, const QString& script, const QString& label, bool enabled) {
    WhenCondition c;
    c.condition = condition;
    c.script = script;
    c.label = label;
    c.enabled = enabled;
    c.key = nextKey_++;
    items_.push_back(c);
    return c.key;
}

WhenCondition* ConditionList::find(int key) {
    for (WhenCondition& c : items_)
        if (c.key == key)
            return &c;
    return nullptr;
}

const WhenCondition* ConditionList::findId(int id) const {
    for (const WhenCondition& c : items_)
        if (id != 0 && c.id == id)
            return &c;
    return nullptr;
}

void ConditionList::remove(int key) {
    items_.removeIf([key](const WhenCondition& c) { return c.key == key; });
}

void ConditionList::removeMadeByScript() {
    items_.removeIf([](const WhenCondition& c) { return c.fromScript; });
}

void ConditionList::addMissing(const ConditionList& other) {
    for (const WhenCondition& o : other.items_) {
        const bool here = std::any_of(items_.begin(), items_.end(), [&o](const WhenCondition& c) {
            return c.condition == o.condition && c.script == o.script && c.label == o.label;
        });
        if (!here)
            add(o.condition, o.script, o.label, o.enabled);
    }
}

void ConditionList::resetKernelState() {
    for (WhenCondition& c : items_) {
        c.state = LineBreakpoint::State::Planned;
        c.id = 0;
        c.hits = 0;
        c.note.clear();
    }
}

void ConditionList::mergeKernelList(const QVector<WhenInfo>& list, const QSet<int>& ignored,
                                    bool fromScript) {
    QSet<int> listed;
    for (const WhenInfo& w : list) {
        if (ignored.contains(w.id))
            continue;
        listed.insert(w.id);
        WhenCondition* c = const_cast<WhenCondition*>(findId(w.id));
        if (c == nullptr) {
            c = find(add(w.condition, w.script, w.label));
            c->id = w.id;
            c->fromScript = fromScript;
            c->state = LineBreakpoint::State::Verified;
        }
        c->hits = w.hits;
    }
    items_.removeIf([&listed](const WhenCondition& c) {
        return c.state == LineBreakpoint::State::Verified && !listed.contains(c.id);
    });
}

QStringList ConditionList::serialize() const {
    QStringList out;
    for (const WhenCondition& c : items_) {
        if (c.fromScript)
            continue;
        QJsonObject o{{"condition", c.condition}, {"enabled", c.enabled}};
        if (!c.script.isEmpty())
            o.insert("script", c.script);
        if (!c.label.isEmpty())
            o.insert("label", c.label);
        out << QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
    }
    return out;
}

ConditionList ConditionList::deserialize(const QStringList& entries) {
    ConditionList l;
    for (const QString& e : entries) {
        const QJsonObject o = QJsonDocument::fromJson(e.toUtf8()).object();
        if (const QString c = o.value("condition").toString(); !c.trimmed().isEmpty())
            l.add(c, o.value("script").toString(), o.value("label").toString(),
                  o.value("enabled").toBool(true));
    }
    return l;
}

} // namespace lvd::gui
