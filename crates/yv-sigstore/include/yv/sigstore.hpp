#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace yv::sigstore {

// ── Constants (parity with uv-sigstore/src/lib.rs, fulcio.rs, rekor.rs) ──

inline constexpr std::string_view SIGSTORE_AUDIENCE = "sigstore";
inline constexpr std::string_view FULCIO_URL = "https://fulcio.sigstore.dev/api/v2/signingCert";
inline constexpr std::string_view REKOR_URL = "https://rekor.sigstore.dev/api/v1/log/entries";
inline constexpr std::string_view DSSE_PAYLOAD_TYPE = "application/vnd.in-toto+json";
inline constexpr std::string_view INTOTO_STATEMENT_V1 = "https://in-toto.io/Statement/v1";
inline constexpr std::string_view PYPI_PUBLISH_PREDICATE_V1 =
    "https://docs.pypi.org/attestations/publish/v1";

// ── Errors ────────────────────────────────────────────────────────────────

class SigningError : public std::runtime_error {
public:
    enum class Kind {
        GenerateKey,
        TokenFormat,
        TokenAudience,
        CertificateRequest,
        Sign,
        Rekor,
        HttpStatus,
        Json,
        EmptyCertificateChain,
        KeyMismatch,
        EnvelopeMismatch,
    };

    SigningError(Kind kind, const std::string& msg)
        : std::runtime_error(msg), kind_(kind) {}

    Kind kind() const noexcept { return kind_; }

private:
    Kind kind_;
};

/// Non-success HTTP status diagnostic with bearer token redaction (parity with http_status.rs).
struct HttpStatusError {
    std::string service; // "Fulcio" or "Rekor"
    int status_code = 0;
    std::string reason;
    std::string detail;

    std::string to_string() const;
};

/// Format an HTTP status error, redacting any exact occurrence of `bearer_token` in body.
HttpStatusError make_http_status_error(std::string service,
                                       int status_code,
                                       std::string_view reason,
                                       std::string_view body,
                                       std::optional<std::string_view> bearer_token = std::nullopt);

// ── SHA-256 & Base64 helpers (OpenSSL EVP) ────────────────────────────────

/// Compute raw 32-byte SHA-256 digest of input bytes.
std::array<uint8_t, 32> sha256_bytes(std::string_view data);
std::array<uint8_t, 32> sha256_file(const std::filesystem::path& path);

/// Compute lowercase 64-char hex SHA-256 digest of input bytes.
std::string sha256_hex(std::string_view data);
std::string sha256_file_hex(const std::filesystem::path& path);

/// Compute lowercase hex digest of arbitrary bytes.
std::string hex_encode(const uint8_t* data, std::size_t len);
std::string hex_encode(std::string_view data);
std::optional<std::vector<uint8_t>> hex_decode(std::string_view hex);

/// Convert hex digest string to standard Base64 (parity with rekor.rs::base64_digest).
std::optional<std::string> hex_digest_to_base64(std::string_view hex_digest);

// ── DSSE (Dead Simple Signing Envelope) ───────────────────────────────────

/// DSSE signature entry.
struct Signature {
    std::string sig; // Base64-encoded signature bytes

    bool operator==(const Signature&) const = default;
};

/// DSSE envelope (parity with uv-sigstore/src/dsse.rs SignedEnvelope + PEP 740).
struct Envelope {
    std::string payload;      // Base64-encoded payload bytes
    std::string payload_type = std::string(DSSE_PAYLOAD_TYPE);
    std::vector<Signature> signatures;

    nlohmann::json to_json() const;
    static Envelope from_json(const nlohmann::json& j);

    std::string to_json_string() const { return to_json().dump(); }
};

/// Alias for PEP 740 / Sigstore terminology.
using EnvelopeAlias = Envelope;

/// Compute DSSE Pre-Authentication Encoding (PAE):
///   "DSSEv1 <len(payloadType)> <payloadType> <len(payload)> <payload>"
std::string create_dsse_pae(std::string_view payload_type, std::string_view payload);

/// Create a DSSE envelope by signing the PAE using an OpenSSL EVP_PKEY (ECDSA P-256 etc.).
/// Returns SHA-256 / ECDSA DER signature Base64-encoded alongside Base64 payload.
Envelope create_dsse_envelope(const std::string& private_key_pem,
                              std::string_view statement,
                              std::string_view payload_type = DSSE_PAYLOAD_TYPE);

/// Verify a DSSE envelope signature against a PEM public key or X.509 certificate.
bool verify_dsse_envelope(const std::string& public_key_or_cert_pem,
                          const Envelope& envelope,
                          std::optional<std::string_view> expected_payload_type = std::nullopt);

/// Decode Base64 payload of a DSSE envelope.
std::optional<std::string> decode_envelope_payload(const Envelope& envelope);

// ── Transparency Log Entry (Sigstore protobuf JSON) ───────────────────────

struct InclusionProof {
    std::string log_index = "0"; // int64 as decimal string
    std::string tree_size = "0"; // int64 as decimal string
    std::string root_hash;       // base64 bytes
    std::vector<std::string> hashes; // base64 bytes
    std::string checkpoint_envelope;

    nlohmann::json to_json() const;
    static InclusionProof from_json(const nlohmann::json& j);
};

struct TransparencyLogEntry {
    std::string log_index = "0";
    std::string log_id_key_id;   // base64 bytes
    std::string kind = "dsse";
    std::string version = "0.0.1";
    std::string integrated_time = "0";
    std::string signed_entry_timestamp; // base64 bytes
    InclusionProof inclusion_proof;
    std::string canonicalized_body;     // base64 bytes

    nlohmann::json to_json() const;
    static TransparencyLogEntry from_json(const nlohmann::json& j);
};

/// Convert legacy Rekor v1 log entry (hex hashes, integer indices) to Sigstore protobuf JSON,
/// matching uv-sigstore/src/rekor.rs.
std::optional<TransparencyLogEntry> parse_rekor_v1_entries(
    const nlohmann::json& rekor_response,
    std::string* error_out = nullptr);

// ── VerificationMaterial & PEP 740 Attestation ────────────────────────────

struct VerificationMaterial {
    std::string certificate; // PEM or base64 DER
    std::vector<TransparencyLogEntry> transparency_entries;

    nlohmann::json to_json() const;
    static VerificationMaterial from_json(const nlohmann::json& j);
};

/// PEP 740 / PyPI Index-Hosted Attestation object (version 1).
struct Attestation {
    int version = 1;
    VerificationMaterial verification_material;
    Envelope envelope;

    nlohmann::json to_json() const;
    static Attestation from_json(const nlohmann::json& j);
    std::string to_json_string() const { return to_json().dump(); }
    static Attestation parse(std::string_view json_str);
};

/// Upstream naming alias.
using AttestationBundle = Attestation;

/// Build an in-toto v1 publish attestation statement JSON string
/// (parity with uv-publish/src/attestations.rs::publish_statement).
std::string build_publish_statement(std::string_view filename,
                                    std::string_view sha256_digest,
                                    std::string_view predicate_type = PYPI_PUBLISH_PREDICATE_V1);

/// Build an in-toto v1 statement JSON string for an arbitrary subject list and predicate.
std::string build_intoto_statement(std::string_view filename,
                                   std::string_view sha256_digest,
                                   std::string_view predicate_type,
                                   const nlohmann::json& predicate = nlohmann::json::object());

/// Sigstore Bundle wrapper (PEP 740 / Sigstore bundle format `application/vnd.dev.sigstore.bundle+json`).
struct Bundle {
    std::string media_type = "application/vnd.dev.sigstore.bundle+json;version=0.3";
    std::optional<VerificationMaterial> verification_material;
    std::optional<Envelope> dsse_envelope;
    std::vector<Attestation> attestations;

    nlohmann::json to_json() const;
    static Bundle from_json(const nlohmann::json& j);
    std::string to_json_string() const { return to_json().dump(); }
    static Bundle parse(std::string_view json_str);
};

// ── Publisher identities (OIDC issuer mapping) ────────────────────────────

enum class Publisher {
    GitHub,
    GitLab,
    Google,
    ActiveState,
};

/// Map OIDC issuer URL to known trusted publisher.
std::optional<Publisher> publisher_from_issuer(std::string_view issuer);
std::string publisher_issuer(Publisher publisher);
std::string publisher_name(Publisher publisher);

// ── SigstoreToken & SignedStatement ───────────────────────────────────────

/// Validated OIDC token with `aud == "sigstore"`.
class SigstoreToken {
public:
    static SigstoreToken parse(std::string_view token);
    const std::string& value() const noexcept { return token_; }

private:
    explicit SigstoreToken(std::string token) : token_(std::move(token)) {}
    std::string token_;
};

/// Signed in-toto statement and verification material (parity with uv-sigstore::SignedStatement).
struct SignedStatement {
    std::string payload;             // Base64-encoded statement bytes
    std::string signature;           // Base64-encoded DER ECDSA signature
    std::string certificate;         // Base64-encoded DER certificate
    nlohmann::json transparency_entry; // Sigstore protobuf JSON

    /// Convert to PEP 740 Attestation object.
    Attestation to_attestation() const;
};

} // namespace yv::sigstore
