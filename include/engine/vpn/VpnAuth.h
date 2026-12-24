// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QList>
#include <QMap>
#include <QPair>
#include <QString>

// What the core tells of the OpenVPN, OpenConnect and IKEv2 endpoints, and what it is answered. The same as in
// core/gen/libcore.proto, without its headers.

struct VpnAuthField {
    QString submissionKey; // names the field in the answer
    QString name;
    QString label;
    QString kind; // text, password, select
    QString value;
    QList<QPair<QString, QString>> options; // value and label
};

// The endpoint waits for this to be answered or cancelled.
struct VpnAuthChallenge {
    QString endpointTag;
    QString id;
    QString kind; // OpenVPN: credentials, secret, message, open-url; OpenConnect: form, browser
    QString username;
    QString message;
    QString banner;
    QString error; // why the answer before this one was refused
    QString url;
    bool echo = false; // the answer is no secret
    qint64 deadline = 0; // in seconds since 1970; 0: none
    QList<VpnAuthField> fields;
};

// An empty one only confirms.
struct VpnAuthAnswer {
    QString username;
    QString password;
    QString secret;
    QMap<QString, QString> formValues; // by submissionKey
};

struct VpnEndpointState {
    QString tag;
    QString state; // connecting, auth-pending, connected, error
    QString error;
    bool connected = false;
    bool authFailed = false; // the server refused the sign-in, and the core does not try again
};
