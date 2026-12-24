/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "xsense/XSenseCrypto.h"

#include <QCryptographicHash>
#include <QLocale>
#include <QMessageAuthenticationCode>
#include <QtEndian>

#include <array>

namespace morfiot::xsense {

namespace {

// Entiers de 3072 bits, limbes de 32 bits, poids faible en tete. Seules les
// operations modulo N utiles a SRP sont ecrites ici.
constexpr int kLimbs = 96;
using Big = std::array<quint32, kLimbs>;

const QByteArray& modulusBytes() {
    static const QByteArray n = QByteArray::fromHex(   // groupe 3072 bits de la RFC 5054
        "FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E088A67CC74020BBEA63B139B22"
        "514A08798E3404DDEF9519B3CD3A431B302B0A6DF25F14374FE1356D6D51C245E485B576625E7EC6"
        "F44C42E9A637ED6B0BFF5CB6F406B7EDEE386BFB5A899FA5AE9F24117C4B1FE649286651ECE45B3D"
        "C2007CB8A163BF0598DA48361C55D39A69163FA8FD24CF5F83655D23DCA3AD961C62F356208552BB"
        "9ED529077096966D670C354E4ABC9804F1746C08CA18217C32905E462E36CE3BE39E772C180E8603"
        "9B2783A2EC07A28FB5C55DF06F4C52C9DE2BCBF6955817183995497CEA956AE515D2261898FA0510"
        "15728E5A8AAAC42DAD33170D04507A33A85521ABDF1CBA64ECFB850458DBEF0A8AEA71575D060C7D"
        "B3970F85A6E1E4C7ABF5AE8CDB0933D71E8C94E04A25619DCEE3D2261AD2EE6BF12FFA06D98A0864"
        "D87602733EC86A64521F2B18177B200CBBE117577A615D6C770988C0BAD946E208E24FA074E5AB31"
        "43DB5BFCE0FD108E4B82D120A93AD2CAFFFFFFFFFFFFFFFF");
    return n;
}

Big fromBytes(const QByteArray& bytes) {   // gros-boutiste, 384 octets au plus
    Big out{};
    for (int i = 0; i < bytes.size() && i < kLimbs * 4; ++i)
        out[i / 4] |= quint32(uchar(bytes[bytes.size() - 1 - i])) << (8 * (i % 4));
    return out;
}

// Octets sans zero inutile, avec un zero de tete si le bit fort est pose : c'est
// la forme que Cognito hache.
QByteArray padded(const Big& v) {
    QByteArray out(kLimbs * 4, '\0');
    for (int i = 0; i < kLimbs; ++i)
        qToBigEndian(v[i], out.data() + (kLimbs - 1 - i) * 4);
    int skip = 0;
    while (skip < out.size() - 1 && out[skip] == '\0')
        ++skip;
    out = out.mid(skip);
    if (uchar(out[0]) & 0x80)
        out.prepend('\0');
    return out;
}

const Big& modulus() {
    static const Big n = fromBytes(modulusBytes());
    return n;
}

bool atLeast(const Big& a, const Big& b) {
    for (int i = kLimbs - 1; i >= 0; --i)
        if (a[i] != b[i])
            return a[i] > b[i];
    return true;
}

// a -= b, la retenue finale est ignoree (arithmetique modulo 2^3072).
void subtract(Big& a, const Big& b) {
    quint64 borrow = 0;
    for (int i = 0; i < kLimbs; ++i) {
        const quint64 r = quint64(a[i]) - b[i] - borrow;
        a[i] = quint32(r);
        borrow = (r >> 32) & 1;
    }
}

Big subMod(Big a, const Big& b) {
    if (atLeast(a, b)) {
        subtract(a, b);
        return a;
    }
    Big d = b;
    subtract(d, a);
    Big out = modulus();
    subtract(out, d);
    return out;
}

// Multiplication de Montgomery : a*b/2^3072 mod N. Les 32 bits faibles de N
// valent tous 1, donc son inverse opposé modulo 2^32 vaut 1.
Big montgomery(const Big& a, const Big& b) {
    const Big& n = modulus();
    std::array<quint32, kLimbs + 2> t{};
    for (int i = 0; i < kLimbs; ++i) {
        quint64 carry = 0;
        for (int j = 0; j < kLimbs; ++j) {
            const quint64 r = quint64(a[j]) * b[i] + t[j] + carry;
            t[j] = quint32(r);
            carry = r >> 32;
        }
        quint64 r = quint64(t[kLimbs]) + carry;
        t[kLimbs] = quint32(r);
        t[kLimbs + 1] = quint32(r >> 32);

        const quint32 m = t[0];
        carry = (quint64(m) * n[0] + t[0]) >> 32;
        for (int j = 1; j < kLimbs; ++j) {
            const quint64 s = quint64(m) * n[j] + t[j] + carry;
            t[j - 1] = quint32(s);
            carry = s >> 32;
        }
        r = quint64(t[kLimbs]) + carry;
        t[kLimbs - 1] = quint32(r);
        t[kLimbs] = t[kLimbs + 1] + quint32(r >> 32);
    }
    Big out;
    std::copy(t.begin(), t.begin() + kLimbs, out.begin());
    if (t[kLimbs] || atLeast(out, n))
        subtract(out, n);
    return out;
}

// R^2 mod N, pour entrer dans le domaine de Montgomery.
const Big& rSquared() {
    static const Big value = []() {
        Big r{};
        subtract(r, modulus());            // R mod N = 2^3072 - N
        for (int i = 0; i < kLimbs * 32; ++i) {
            const bool overflow = r[kLimbs - 1] & 0x80000000u;
            for (int j = kLimbs - 1; j > 0; --j)
                r[j] = (r[j] << 1) | (r[j - 1] >> 31);
            r[0] <<= 1;
            if (overflow || atLeast(r, modulus()))
                subtract(r, modulus());
        }
        return r;
    }();
    return value;
}

Big mulMod(const Big& a, const Big& b) { return montgomery(montgomery(a, b), rSquared()); }

Big powMod(const Big& base, const QByteArray& exponent) {
    Big one{};
    one[0] = 1;
    const Big b = montgomery(base, rSquared());
    Big acc = montgomery(one, rSquared());
    for (const char byte : exponent)
        for (int bit = 7; bit >= 0; --bit) {
            acc = montgomery(acc, acc);
            if ((uchar(byte) >> bit) & 1)
                acc = montgomery(acc, b);
        }
    return montgomery(acc, one);
}

QByteArray sha256(const QByteArray& data) {
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}

// Hexadecimal du service -> octets, avec la meme regle de zero de tete.
QByteArray paddedHex(QByteArray hex) {
    if (hex.size() % 2)
        hex.prepend('0');
    else if (!hex.isEmpty() && QByteArray("89abcdefABCDEF").contains(hex[0]))
        hex.prepend("00");
    return QByteArray::fromHex(hex);
}

Big two() {
    Big g{};
    g[0] = 2;
    return g;
}

} // namespace

Srp::Srp(const QByteArray& randomA) : m_a(randomA) {
    m_publicHex = padded(powMod(two(), m_a)).toHex();
    while (m_publicHex.startsWith('0'))
        m_publicHex.remove(0, 1);
}

QByteArray Srp::signature(const QString& poolName, const QString& userId, const QString& password,
                          const QByteArray& saltHex, const QByteArray& serverBHex,
                          const QByteArray& secretBlock, const QByteArray& timestamp) const {
    const QByteArray bBytes = QByteArray::fromHex(serverBHex.size() % 2 ? '0' + serverBHex : serverBHex);
    if (bBytes.isEmpty() || bBytes.size() > kLimbs * 4)
        return {};
    Big b = fromBytes(bBytes);
    if (atLeast(b, modulus()))
        subtract(b, modulus());
    const Big big_a = powMod(two(), m_a);
    const QByteArray u = sha256(padded(big_a) + padded(b));
    const QByteArray nPadded = QByteArray(1, '\0') + modulusBytes();
    const QByteArray k = sha256(nPadded + QByteArray(1, '\2'));
    const QByteArray x = sha256(
        paddedHex(saltHex) + sha256((poolName + userId + u':' + password).toUtf8()));

    // S = (B - k*g^x) ^ (a + u*x), l'exposant etant applique en deux puissances.
    const Big base = subMod(b, mulMod(fromBytes(k), powMod(two(), x)));
    const Big s = mulMod(powMod(base, m_a), powMod(powMod(base, u), x));

    const QByteArray prk = hmacSha256(padded(fromBytes(u)), padded(s));
    const QByteArray key = hmacSha256(prk, QByteArray("Caldera Derived Key\x01")).left(16);
    return hmacSha256(key, poolName.toUtf8() + userId.toUtf8() + secretBlock + timestamp).toBase64();
}

QByteArray cognitoTimestamp(const QDateTime& utc) {
    return QLocale::c().toString(utc, QStringLiteral("ddd MMM d HH:mm:ss 'UTC' yyyy")).toLatin1();
}

QByteArray hmacSha256(const QByteArray& key, const QByteArray& message) {
    return QMessageAuthenticationCode::hash(message, key, QCryptographicHash::Sha256);
}

QByteArray sigV4Get(const QByteArray& path, const QByteArray& query,
                    const QList<QPair<QByteArray, QByteArray>>& headers, const QByteArray& keyId,
                    const QByteArray& secret, const QByteArray& region, const QByteArray& amzDate) {
    QByteArray canonical = "GET\n" + path + '\n' + query + '\n';
    QByteArray names;
    for (const auto& h : headers) {
        canonical += h.first + ':' + h.second + '\n';
        names += (names.isEmpty() ? "" : ";") + h.first;
    }
    canonical += '\n' + names + '\n' + sha256({}).toHex();
    const QByteArray day = amzDate.left(8);
    const QByteArray scope = day + '/' + region + "/iotdata/aws4_request";
    const QByteArray toSign =
        "AWS4-HMAC-SHA256\n" + amzDate + '\n' + scope + '\n' + sha256(canonical).toHex();
    const QByteArray key = hmacSha256(
        hmacSha256(hmacSha256(hmacSha256("AWS4" + secret, day), region), "iotdata"), "aws4_request");
    return "AWS4-HMAC-SHA256 Credential=" + keyId + '/' + scope + ", SignedHeaders=" + names
           + ", Signature=" + hmacSha256(key, toSign).toHex();
}

} // namespace morfiot::xsense
