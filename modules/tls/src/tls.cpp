// The server's side of TLS for a page that is its programs' network, with the authority whose
// certificates it shows. Bytes come in and bytes go out: nothing here opens a connection or reads
// HTTP. web/src/tls.ts calls it.
//
// Nothing is called back. A call leaves what came of it with the connection, and `tls_report' says
// where that is.
#include <arpa/inet.h>
#include <mbedtls/asn1.h>
#include <mbedtls/ecp.h>
#include <mbedtls/oid.h>
#include <mbedtls/pem.h>
#include <mbedtls/pk.h>
#include <mbedtls/ssl.h>
#include <mbedtls/ssl_ciphersuites.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>
import std;

// What the module asks of whoever instantiates it.
extern "C" {
[[clang::import_module("env"), clang::import_name("random")]] void host_random(unsigned char* to,
                                                                               std::size_t size);
// Seconds since 1970.
[[clang::import_module("env"), clang::import_name("now")]] double host_now();

psa_status_t mbedtls_psa_external_get_random(mbedtls_psa_external_random_context_t*,
                                             std::uint8_t* to, std::size_t size,
                                             std::size_t* length) {
    host_random(to, size);
    *length = size;
    return PSA_SUCCESS;
}
}

namespace {

/** What the page puts in at a time at most. */
constexpr std::size_t kStaging = 65536;
constexpr std::size_t kLongestName = 253;
/** Certificates that are kept; the one used least recently that no connection has makes room. */
constexpr int kMostCertificates = 1024;
constexpr std::int64_t kDay = 86400;
/** A certificate of a host is good from a day ago, and for so long in all at most 397 days. */
constexpr std::int64_t kHostDays = 390, kAuthorityDays = 3650;
constexpr const char* kAuthorityName = "CN=This page's network (openkal-web)";

/** What a report's `events' says. */
constexpr std::uint32_t kFinished = 1, kFailed = 2;

unsigned char g_staging[kStaging];

int random_of(void*, unsigned char* to, std::size_t size) {
    host_random(to, size);
    return 0;
}

/** Bytes that wait to be taken. */
struct Bytes {
    unsigned char* at;
    std::size_t size, room;

    bool add(const unsigned char* from, std::size_t count) {
        if (count > room - size) {
            const std::size_t more = std::max(size + count, 2 * room);
            auto* moved = static_cast<unsigned char*>(std::realloc(at, more));
            if (!moved)
                return false;
            at = moved;
            room = more;
        }
        std::memcpy(at + size, from, count);
        size += count;
        return true;
    }
    void drop() {
        std::free(at);
        *this = {};
    }
    /** Empties, and keeps no more room than a connection needs between two calls. */
    void clear() {
        if (room > kStaging / 4)
            drop();
        size = 0;
    }
};

/** A name a certificate can be made for: a host's, in small letters, or an address. */
struct Name {
    char text[kLongestName + 1];
    unsigned char address[16];
    std::size_t address_size;
};

bool read_name(std::string_view given, Name& name) {
    name = {};
    if (given.size() > 2 && given.front() == '[' && given.back() == ']')
        given = given.substr(1, given.size() - 2);
    if (given.ends_with('.'))
        given.remove_suffix(1);
    if (given.empty() || given.size() > kLongestName || given.contains('\0'))
        return false;
    for (std::size_t index = 0; index < given.size(); ++index) {
        const char letter = given[index];
        name.text[index] =
            letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter;
    }
    if (inet_pton(AF_INET, name.text, name.address) == 1) {
        name.address_size = 4;
        return true;
    }
    if (inet_pton(AF_INET6, name.text, name.address) == 1) {
        name.address_size = 16;
        return true;
    }
    const std::string_view text{name.text, given.size()};
    if (text.starts_with('.') || text.contains(".."))
        return false;
    return std::ranges::all_of(text, [](char letter) {
        return (letter >= 'a' && letter <= 'z') || (letter >= '0' && letter <= '9') ||
               letter == '-' || letter == '_' || letter == '.';
    });
}

/** `YYYYMMDDhhmmss', as certificates have their times. */
void write_time(std::int64_t seconds, char (&to)[15]) {
    const std::chrono::sys_seconds at{std::chrono::seconds{seconds}};
    const auto day = std::chrono::floor<std::chrono::days>(at);
    const std::chrono::year_month_day date{day};
    const std::chrono::hh_mm_ss time{at - day};
    const auto digits = [&to](int from, int count, unsigned value) {
        for (int index = from + count - 1; index >= from; --index, value /= 10)
            to[index] = static_cast<char>('0' + value % 10);
    };
    digits(0, 4, static_cast<unsigned>(static_cast<int>(date.year())));
    digits(4, 2, static_cast<unsigned>(date.month()));
    digits(6, 2, static_cast<unsigned>(date.day()));
    digits(8, 2, static_cast<unsigned>(time.hours().count()));
    digits(10, 2, static_cast<unsigned>(time.minutes().count()));
    digits(12, 2, static_cast<unsigned>(time.seconds().count()));
    to[14] = '\0';
}

// The authority's key and one key for all hosts: both are made in the page and stay in this memory.
mbedtls_pk_context g_authority_key, g_host_key;
mbedtls_ssl_config g_config;
char g_authority[2048];

/**
 * A certificate signed by the authority, into the end of `to' (as Mbed TLS writes DER); its size,
 * or an error below 0. Without a host it is the authority's own.
 */
int write_certificate(const char* subject, const Name* host, unsigned char* to, std::size_t room) {
    mbedtls_x509write_cert certificate;
    mbedtls_x509write_crt_init(&certificate);
    const bool is_authority = !host;
    mbedtls_x509write_crt_set_version(&certificate, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&certificate, MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&certificate,
                                          is_authority ? &g_authority_key : &g_host_key);
    mbedtls_x509write_crt_set_issuer_key(&certificate, &g_authority_key);

    unsigned char serial[16];
    host_random(serial, sizeof serial);
    serial[0] = (serial[0] & 0x3f) | 0x40;  // positive, and of the same length each time
    const auto now = static_cast<std::int64_t>(host_now());
    char from[15], until[15];
    write_time(now - kDay, from);
    write_time(now + (is_authority ? kAuthorityDays : kHostDays) * kDay, until);

    int result = mbedtls_x509write_crt_set_subject_name(&certificate, subject);
    const auto then = [&result](auto&& step) {
        if (result == 0)
            result = step();
    };
    then([&] { return mbedtls_x509write_crt_set_issuer_name(&certificate, kAuthorityName); });
    then([&] { return mbedtls_x509write_crt_set_serial_raw(&certificate, serial, sizeof serial); });
    then([&] { return mbedtls_x509write_crt_set_validity(&certificate, from, until); });
    then([&] {
        return mbedtls_x509write_crt_set_basic_constraints(&certificate, is_authority,
                                                           is_authority ? 0 : -1);
    });
    then([&] {
        return mbedtls_x509write_crt_set_key_usage(&certificate,
                                                   is_authority
                                                       ? MBEDTLS_X509_KU_KEY_CERT_SIGN
                                                       : MBEDTLS_X509_KU_DIGITAL_SIGNATURE);
    });
    then([&] { return mbedtls_x509write_crt_set_subject_key_identifier(&certificate); });
    then([&] { return mbedtls_x509write_crt_set_authority_key_identifier(&certificate); });
    mbedtls_asn1_sequence serves{};
    mbedtls_x509_san_list alternative{};
    if (host) {
        serves.buf.tag = MBEDTLS_ASN1_OID;
        serves.buf.p = reinterpret_cast<unsigned char*>(const_cast<char*>(MBEDTLS_OID_SERVER_AUTH));
        serves.buf.len = MBEDTLS_OID_SIZE(MBEDTLS_OID_SERVER_AUTH);
        then([&] { return mbedtls_x509write_crt_set_ext_key_usage(&certificate, &serves); });
        auto& value = alternative.node.san.unstructured_name;
        if (host->address_size) {
            alternative.node.type = MBEDTLS_X509_SAN_IP_ADDRESS;
            value.p = const_cast<unsigned char*>(host->address);
            value.len = host->address_size;
        } else {
            alternative.node.type = MBEDTLS_X509_SAN_DNS_NAME;
            value.p = reinterpret_cast<unsigned char*>(const_cast<char*>(host->text));
            value.len = std::strlen(host->text);
        }
        then([&] {
            return mbedtls_x509write_crt_set_subject_alternative_name(&certificate, &alternative);
        });
    }
    then([&] { return mbedtls_x509write_crt_der(&certificate, to, room, random_of, nullptr); });
    mbedtls_x509write_crt_free(&certificate);
    return result;
}

struct Certificate {
    mbedtls_x509_crt chain;
    char name[kLongestName + 1];
    /** Connections that have it. */
    int users;
    Certificate* next;
};

/** The one used most recently first. */
Certificate* g_certificates;
int g_certificate_count;

/** The certificate of a name, made where there is none. Nothing where there is no memory. */
Certificate* certificate_of(const Name& name) {
    for (Certificate** link = &g_certificates; *link; link = &(*link)->next) {
        Certificate* found = *link;
        if (std::strcmp(found->name, name.text) != 0)
            continue;
        *link = found->next;
        found->next = g_certificates;
        return g_certificates = found;
    }
    // A name may be longer than a common name may be; the name that counts is the alternative one.
    char subject[80] = "CN=";
    const std::string_view text{name.text};
    constexpr std::size_t kLongestCommonName = 64;
    const std::string_view common =
        text.size() <= kLongestCommonName ? text : "a host of this page's network";
    std::memcpy(subject + 3, common.data(), common.size());
    subject[3 + common.size()] = '\0';

    unsigned char der[1024];
    const int size = write_certificate(subject, &name, der, sizeof der);
    if (size < 0)
        return nullptr;
    auto* made = static_cast<Certificate*>(std::calloc(1, sizeof(Certificate)));
    if (!made)
        return nullptr;
    mbedtls_x509_crt_init(&made->chain);
    if (mbedtls_x509_crt_parse_der(&made->chain, der + sizeof der - size,
                                   static_cast<std::size_t>(size)) != 0) {
        mbedtls_x509_crt_free(&made->chain);
        std::free(made);
        return nullptr;
    }
    std::memcpy(made->name, name.text, sizeof made->name);

    if (g_certificate_count >= kMostCertificates) {
        Certificate** last = nullptr;
        for (Certificate** link = &g_certificates; *link; link = &(*link)->next)
            if ((*link)->users == 0)
                last = link;
        if (last) {
            Certificate* old = *last;
            *last = old->next;
            mbedtls_x509_crt_free(&old->chain);
            std::free(old);
            --g_certificate_count;
        }
    }
    ++g_certificate_count;
    made->next = g_certificates;
    return g_certificates = made;
}

struct Connection {
    mbedtls_ssl_context ssl;
    Certificate* certificate;
    /** What is being taken of the program, not read yet. */
    const unsigned char* input;
    std::size_t input_left;
    /** For the program, what it said, and what is to be written once the handshake is over. */
    Bytes out, came, waiting;
    char address[kLongestName];
    std::size_t address_size;
    char host[kLongestName + 1];
    char why[128];
    std::uint32_t events;
    bool is_failed, is_heard_out, is_finishing, is_finished;
};

/** The words for an error of Mbed TLS that a program's side can cause. */
const char* words_of(int error) {
    switch (error) {
        case MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE:
            return "the program gave an alert";
        case MBEDTLS_ERR_SSL_HANDSHAKE_FAILURE:
            return "no cipher suite, group or signature in common";
        case MBEDTLS_ERR_SSL_BAD_PROTOCOL_VERSION:
            return "the program speaks neither TLS 1.2 nor 1.3";
        case MBEDTLS_ERR_SSL_NO_APPLICATION_PROTOCOL:
            return "the program offers protocols, http/1.1 not among them";
        case MBEDTLS_ERR_SSL_UNRECOGNIZED_NAME:
            return "no certificate can be made for the name asked for";
        case MBEDTLS_ERR_SSL_INVALID_MAC:
            return "bytes were changed on the way";
        case MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY:
            return "the program closed before the handshake was over";
        case MBEDTLS_ERR_SSL_DECODE_ERROR:
        case MBEDTLS_ERR_SSL_INVALID_RECORD:
        case MBEDTLS_ERR_SSL_ILLEGAL_PARAMETER:
        case MBEDTLS_ERR_SSL_UNEXPECTED_MESSAGE:
        case MBEDTLS_ERR_SSL_UNSUPPORTED_EXTENSION:
            return "what came is not TLS as it should be";
        case MBEDTLS_ERR_SSL_ALLOC_FAILED:
            return "there is no memory for the connection";
        default:
            return "the TLS connection failed";
    }
}

/**
 * The alert that ended the connection, or -1. Which one it was is nowhere else than in the message
 * that came (RFC 8446, 6). One that does not accept the server's first message in TLS 1.3 says so
 * before it has keys, in the clear (OpenSSL does): Mbed TLS takes that record of 2 bytes for a
 * damaged one.
 */
int alert_of(mbedtls_ssl_context& ssl, int error) {
    if (error == MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE)
        return ssl.MBEDTLS_PRIVATE(in_msg)[1];
    if (error != MBEDTLS_ERR_SSL_INVALID_MAC || mbedtls_ssl_is_handshake_over(&ssl))
        return -1;
    const unsigned char* record = ssl.MBEDTLS_PRIVATE(in_hdr);
    const bool is_plain_alert = record[0] == MBEDTLS_SSL_MSG_ALERT && record[3] == 0 &&
                                record[4] == 2 && record[5] == MBEDTLS_SSL_ALERT_LEVEL_FATAL;
    return is_plain_alert ? record[6] : -1;
}

void fail(Connection& connection, int error) {
    if (connection.is_failed)
        return;
    connection.is_failed = true;
    connection.events |= kFailed;
    const int alert = alert_of(connection.ssl, error);
    if (alert >= 0)
        error = MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE;
    char* at = connection.why;
    char* const end = connection.why + sizeof connection.why - 1;
    const auto say = [&](std::string_view words) {
        const auto count = std::min(words.size(), static_cast<std::size_t>(end - at));
        std::memcpy(at, words.data(), count);
        at += count;
    };
    say(words_of(error));
    if (alert >= 0) {
        char number[4];
        say(" (");
        say({number, std::to_chars(number, number + sizeof number, alert).ptr});
        if (alert == MBEDTLS_SSL_ALERT_MSG_UNKNOWN_CA)
            say(", it does not trust the authority");
        say(")");
    } else {
        char number[8];
        say(" (-0x");
        say({number, std::to_chars(number, number + sizeof number, -error, 16).ptr});
        say(")");
    }
    *at = '\0';
}

// Mbed TLS reads of what is being taken and writes behind what waits for the program.
int send_to(void* context, const unsigned char* from, std::size_t size) {
    auto& connection = *static_cast<Connection*>(context);
    return connection.out.add(from, size) ? static_cast<int>(size) : MBEDTLS_ERR_SSL_ALLOC_FAILED;
}
int receive_from(void* context, unsigned char* to, std::size_t size) {
    auto& connection = *static_cast<Connection*>(context);
    const std::size_t count = std::min(size, connection.input_left);
    if (count == 0)
        return MBEDTLS_ERR_SSL_WANT_READ;
    std::memcpy(to, connection.input, count);
    connection.input += count;
    connection.input_left -= count;
    return static_cast<int>(count);
}

/** Once the program's first message was read: which certificate it is shown. */
int choose_certificate(mbedtls_ssl_context* ssl) {
    auto& connection = *static_cast<Connection*>(mbedtls_ssl_get_user_data_p(ssl));
    std::size_t size = 0;
    const unsigned char* said = mbedtls_ssl_get_hs_sni(ssl, &size);
    const std::string_view given =
        said ? std::string_view{reinterpret_cast<const char*>(said), size}
             : std::string_view{connection.address, connection.address_size};
    Name name;
    if (!read_name(given, name)) {
        mbedtls_ssl_send_alert_message(ssl, MBEDTLS_SSL_ALERT_LEVEL_FATAL,
                                       MBEDTLS_SSL_ALERT_MSG_UNRECOGNIZED_NAME);
        return MBEDTLS_ERR_SSL_UNRECOGNIZED_NAME;
    }
    if (said)
        std::memcpy(connection.host, name.text, sizeof connection.host);
    // A program that is asked to begin again says the same name, and is shown the same.
    if (!connection.certificate || std::strcmp(connection.certificate->name, name.text) != 0) {
        Certificate* certificate = certificate_of(name);
        if (!certificate)
            return MBEDTLS_ERR_SSL_ALLOC_FAILED;
        if (connection.certificate)
            --connection.certificate->users;
        ++certificate->users;
        connection.certificate = certificate;
    }
    return mbedtls_ssl_set_hs_own_cert(ssl, &connection.certificate->chain, &g_host_key);
}

void write_now(Connection& connection, const unsigned char* from, std::size_t size) {
    while (size && !connection.is_failed) {
        const int written = mbedtls_ssl_write(&connection.ssl, from, size);
        if (written <= 0)
            return fail(connection, written);
        from += written;
        size -= static_cast<std::size_t>(written);
    }
}

/** What was kept back until the handshake was over. */
void write_waiting(Connection& connection) {
    write_now(connection, connection.waiting.at, connection.waiting.size);
    connection.waiting.drop();
    if (connection.is_finishing && !connection.is_failed)
        mbedtls_ssl_close_notify(&connection.ssl);
}

/** Goes as far as what was taken allows. */
void go_on(Connection& connection) {
    static unsigned char some[MBEDTLS_SSL_IN_CONTENT_LEN];
    // Mbed TLS asks for more also after a message that carries nothing of the program's, with more
    // of what was taken behind it: it is over when a call that asks for more read nothing.
    while (!connection.is_failed && !connection.is_heard_out) {
        const std::size_t left = connection.input_left;
        const auto is_over = [&connection, left] {
            return connection.input_left == 0 || connection.input_left == left;
        };
        if (!mbedtls_ssl_is_handshake_over(&connection.ssl)) {
            const int result = mbedtls_ssl_handshake(&connection.ssl);
            if (result == MBEDTLS_ERR_SSL_WANT_READ) {
                if (is_over())
                    return;
                continue;
            }
            if (result != 0)
                return fail(connection, result);
            write_waiting(connection);
            continue;
        }
        const int result = mbedtls_ssl_read(&connection.ssl, some, sizeof some);
        if (result > 0) {
            if (!connection.came.add(some, static_cast<std::size_t>(result)))
                return fail(connection, MBEDTLS_ERR_SSL_ALLOC_FAILED);
        } else if (result == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
            connection.is_heard_out = true;
            connection.events |= kFinished;
        } else if (result == MBEDTLS_ERR_SSL_WANT_READ) {
            if (is_over())
                return;
        } else {
            return fail(connection, result);
        }
    }
}

struct Report {
    const unsigned char* out;
    std::size_t out_size;
    const unsigned char* came;
    std::size_t came_size;
    std::uint32_t events;
    const char* host;
    const char* why;
};
Report g_report;

int make_key(mbedtls_pk_context& key) {
    mbedtls_pk_init(&key);
    const int result = mbedtls_pk_setup(&key, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY));
    if (result != 0)
        return result;
    return mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(key), random_of, nullptr);
}

/** The server's side as every connection has it. */
int configure() {
    // The order is ours in TLS 1.2. In TLS 1.3 Mbed TLS takes the first of the program's that is
    // here.
    static constexpr int kSuites[] = {MBEDTLS_TLS1_3_CHACHA20_POLY1305_SHA256,
                                      MBEDTLS_TLS1_3_AES_128_GCM_SHA256,
                                      MBEDTLS_TLS1_3_AES_256_GCM_SHA384,
                                      MBEDTLS_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256,
                                      MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
                                      MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384,
                                      0};
    static constexpr std::uint16_t kGroups[] = {MBEDTLS_SSL_IANA_TLS_GROUP_X25519,
                                                MBEDTLS_SSL_IANA_TLS_GROUP_SECP256R1,
                                                MBEDTLS_SSL_IANA_TLS_GROUP_NONE};
    static constexpr std::uint16_t kSignatures[] = {MBEDTLS_TLS1_3_SIG_ECDSA_SECP256R1_SHA256,
                                                    MBEDTLS_TLS1_3_SIG_NONE};
    static const char* kProtocols[] = {"http/1.1", nullptr};
    mbedtls_ssl_config_init(&g_config);
    const int result =
        mbedtls_ssl_config_defaults(&g_config, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT);
    if (result != 0)
        return result;
    mbedtls_ssl_conf_rng(&g_config, random_of, nullptr);
    mbedtls_ssl_conf_ciphersuites(&g_config, kSuites);
    mbedtls_ssl_conf_groups(&g_config, kGroups);
    mbedtls_ssl_conf_sig_algs(&g_config, kSignatures);
    mbedtls_ssl_conf_cert_cb(&g_config, choose_certificate);
    return mbedtls_ssl_conf_alpn_protocols(&g_config, kProtocols);
}

}  // namespace

extern "C" {

/** Where what is given to the next call is put; `tls_staging_size' bytes. */
[[gnu::used]] unsigned char* tls_staging() {
    return g_staging;
}
[[gnu::used]] std::size_t tls_staging_size() {
    return kStaging;
}

/** Makes the authority; once, before all else. 0, or an error of Mbed TLS. */
[[gnu::used]] int tls_start() {
    if (psa_crypto_init() != PSA_SUCCESS)
        return -1;
    int result = make_key(g_authority_key);
    if (result == 0)
        result = make_key(g_host_key);
    if (result != 0)
        return result;
    unsigned char der[1024];
    const int size = write_certificate(kAuthorityName, nullptr, der, sizeof der);
    if (size < 0)
        return size;
    std::size_t written = 0;
    result =
        mbedtls_pem_write_buffer("-----BEGIN CERTIFICATE-----\n", "-----END CERTIFICATE-----\n",
                                 der + sizeof der - size, static_cast<std::size_t>(size),
                                 reinterpret_cast<unsigned char*>(g_authority), sizeof g_authority,
                                 &written);
    return result != 0 ? result : configure();
}

/** The authority's certificate as PEM, ended by a zero. */
[[gnu::used]] const char* tls_authority() {
    return g_authority;
}

/** A connection of a program that connected to the address in the staging; null where there is no
 * memory. */
[[gnu::used]] Connection* tls_open(std::size_t size) {
    auto* connection = static_cast<Connection*>(std::calloc(1, sizeof(Connection)));
    if (!connection)
        return nullptr;
    // One that is too long is left out: then a program that names no host has no certificate.
    if (size <= kLongestName) {
        std::memcpy(connection->address, g_staging, size);
        connection->address_size = size;
    }
    mbedtls_ssl_init(&connection->ssl);
    if (mbedtls_ssl_setup(&connection->ssl, &g_config) != 0) {
        mbedtls_ssl_free(&connection->ssl);
        std::free(connection);
        return nullptr;
    }
    mbedtls_ssl_set_user_data_p(&connection->ssl, connection);
    mbedtls_ssl_set_bio(&connection->ssl, connection, send_to, receive_from, nullptr);
    return connection;
}

/** So many bytes in the staging came from the program, encrypted. */
[[gnu::used]] void tls_take(Connection* connection, std::size_t size) {
    connection->input = g_staging;
    connection->input_left = std::min(size, kStaging);
    go_on(*connection);
    connection->input = nullptr;
    connection->input_left = 0;
}

/** So many bytes in the staging are for the program, in the clear. */
[[gnu::used]] void tls_write(Connection* connection, std::size_t size) {
    size = std::min(size, kStaging);
    if (connection->is_failed || connection->is_finished)
        return;
    if (mbedtls_ssl_is_handshake_over(&connection->ssl))
        return write_now(*connection, g_staging, size);
    if (!connection->waiting.add(g_staging, size))
        fail(*connection, MBEDTLS_ERR_SSL_ALLOC_FAILED);
}

/** Nothing more is written. */
[[gnu::used]] void tls_finish(Connection* connection) {
    if (connection->is_failed || connection->is_finished)
        return;
    connection->is_finished = true;
    if (mbedtls_ssl_is_handshake_over(&connection->ssl))
        mbedtls_ssl_close_notify(&connection->ssl);
    else
        connection->is_finishing = true;
}

/** What the last calls left. It is good until the next call. */
[[gnu::used]] const Report* tls_report(Connection* connection) {
    g_report = {connection->out.at,    connection->out.size, connection->came.at,
                connection->came.size, connection->events,   connection->host,
                connection->why};
    return &g_report;
}

/** What the report told of was taken. */
[[gnu::used]] void tls_taken(Connection* connection) {
    connection->out.clear();
    connection->came.clear();
    connection->events = 0;
}

[[gnu::used]] void tls_close(Connection* connection) {
    mbedtls_ssl_free(&connection->ssl);
    if (connection->certificate)
        --connection->certificate->users;
    connection->out.drop();
    connection->came.drop();
    connection->waiting.drop();
    std::free(connection);
}

}  // extern "C"
