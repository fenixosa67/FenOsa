// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

// What the core's IKEv2 library accepts. Each check says in one sentence what is wrong, or nothing.
namespace Configs::Checks {
    // Names of algorithms with dashes between them, for the IKE connection or for the ESP tunnel inside it.
    QString Ikev2Proposal(const QString &text, bool isForIke);
    // Algorithms that the core takes only when they are named: they are too weak to be offered by itself.
    QString Ikev2WeakAlgorithm(const QString &proposal);
    // An address, a domain name, an e-mail address, or one of the marked forms "dn:", "@#", "@@" and "@".
    QString Ikev2Identity(const QString &text);
}
