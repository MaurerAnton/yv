#include "yv/sigstore.hpp"
#include "yv/auth.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/sha.h>
#include <openssl/x509.h>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace yv::sigstore {

// ============================================================================
// HttpStatusError
// ============================================================================

std::string HttpStatusError::to_string() const {
    std::string out = service + " returned HTTP " + std::to_string(status_code);
    if (!reason.empty()) out += " " + reason;
    if (!detail.empty()) out += ": " + detail;
    return out;
}

HttpStatusError make_http_status_error(std::string service,
                                       int status_code,
                                       std::string_view reason,
                                       std::string_view body,
                                       std::optional<std::string_view> bearer_token) {
    HttpStatusError err;
    err.service = std::move(service);
    err.status_code = status_code;
    err.reason = std::string(reason);

    // Trim surrounding whitespace from body.
    while (!body.empty() && static_cast<unsigned char>(body.front()) <= 0x20) body.remove_prefix(1);
    while (!body.empty() && static_cast<unsigned char>(body.back()) <= 0x20) body.remove_suffix(1);

    std::string msg(body);
    if (bearer_token.has_value() && !bearer_token->empty()) {
        // Redact exact matches of the bearer token before display.
        std::size_t pos = 0;
        while ((pos = msg.find(*bearer_token, pos)) != std::string::npos) {
            msg.replace(pos, bearer_token->size(), "[REDACTED]");
            pos += 10;
        }
    }
    err.detail = std::move(msg);
    return err;
}

// ============================================================================
// Hex & SHA-256 (OpenSSL EVP) & Base64 helpers
// ============================================================================

std::string hex_encode(const uint8_t* data, std::size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.resize(len * 2);
    for (std::size_t i = 0; i < len; ++i) {
        out[i * 2] = kHex[data[i] >> 4];
        out[i * 2 + 1] = kHex[data[i] & 0x0F];
    }
    return out;
}

std::string hex_encode(std::string_view data) {
    return hex_encode(reinterpret_cast<const uint8_t*>(data.data()), data.size());
}

std::optional<std::vector<uint8_t>> hex_decode(std::string_view hex) {
    if (hex.size() % 2 != 0) return std::nullopt;
    auto val = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    std::vector<uint8_t> out;
    out.reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        int hi = val(hex[i]);
        int lo = val(hex[i + 1]);
        if (hi < 0 || lo < 0) return std::nullopt;
        out.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return out;
}

std::array<uint8_t, 32> sha256_bytes(std::string_view data) {
    std::array<uint8_t, 32> digest{};
    unsigned int out_len = 0;
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) throw SigningError(SigningError::Kind::Sign, "Failed to allocate EVP_MD_CTX");
    if (EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) != 1 ||
        EVP_DigestUpdate(ctx, data.data(), data.size()) != 1 ||
        EVP_DigestFinal_ex(ctx, digest.data(), &out_len) != 1) {
        EVP_MD_CTX_free(ctx);
        throw SigningError(SigningError::Kind::Sign, "Failed to compute SHA-256 digest");
    }
    EVP_MD_CTX_free(ctx);
    return digest;
}

std::array<uint8_t, 32> sha256_file(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        throw SigningError(SigningError::Kind::HttpStatus,
                           "Failed to open file for SHA-256: " + path.string());
    }
    std::array<uint8_t, 32> digest{};
    unsigned int out_len = 0;
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) throw SigningError(SigningError::Kind::Sign, "Failed to allocate EVP_MD_CTX");
    if (EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) != 1) {
        EVP_MD_CTX_free(ctx);
        throw SigningError(SigningError::Kind::Sign, "Failed to initialize SHA-256");
    }
    char buf[8192];
    while (f) {
        f.read(buf, sizeof(buf));
        std::streamsize got = f.gcount();
        if (got > 0) {
            if (EVP_DigestUpdate(ctx, buf, static_cast<std::size_t>(got)) != 1) {
                EVP_MD_CTX_free(ctx);
                throw SigningError(SigningError::Kind::Sign, "Failed to update SHA-256");
            }
        }
    }
    if (EVP_DigestFinal_ex(ctx, digest.data(), &out_len) != 1) {
        EVP_MD_CTX_free(ctx);
        throw SigningError(SigningError::Kind::Sign, "Failed to finalize SHA-256");
    }
    EVP_MD_CTX_free(ctx);
    return digest;
}

std::string sha256_hex(std::string_view data) {
    auto d = sha256_bytes(data);
    return hex_encode(d.data(), d.size());
}

std::string sha256_file_hex(const std::filesystem::path& path) {
    auto d = sha256_file(path);
    return hex_encode(d.data(), d.size());
}

std::optional<std::string> hex_digest_to_base64(std::string_view hex_digest) {
    if (hex_digest.size() != 64) return std::nullopt;
    auto bytes = hex_decode(hex_digest);
    if (!bytes) return std::nullopt;
    return yv::auth::base64_encode(
        std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
}

// ============================================================================
// DSSE (Dead Simple Signing Envelope) + OpenSSL ECDSA signing/verification
// ============================================================================

std::string create_dsse_pae(std::string_view payload_type, std::string_view payload) {
    // DSSEv1 <len(payloadType)> <payloadType> <len(payload)> <payload>
    std::string out = "DSSEv1 ";
    out += std::to_string(payload_type.size());
    out += ' ';
    out += payload_type;
    out += ' ';
    out += std::to_string(payload.size());
    out += ' ';
    out += payload;
    return out;
}

nlohmann::json Envelope::to_json() const {
    nlohmann::json sigs = nlohmann::json::array();
    for (const auto& s : signatures) {
        sigs.push_back(nlohmann::json{{"sig", s.sig}});
    }
    return nlohmann::json{
        {"payload", payload},
        {"payloadType", payload_type},
        {"signatures", std::move(sigs)},
    };
}

Envelope Envelope::from_json(const nlohmann::json& j) {
    Envelope env;
    if (!j.is_object()) return env;
    if (auto it = j.find("payload"); it != j.end() && it->is_string()) {
        env.payload = it->get<std::string>();
    }
    if (auto it = j.find("payloadType"); it != j.end() && it->is_string()) {
        env.payload_type = it->get<std::string>();
    }
    if (auto it = j.find("signatures"); it != j.end() && it->is_array()) {
        for (const auto& item : *it) {
            if (item.is_object()) {
                if (auto sit = item.find("sig"); sit != item.end() && sit->is_string()) {
                    env.signatures.push_back(Signature{sit->get<std::string>()});
                }
            }
        }
    }
    return env;
}

std::optional<std::string> decode_envelope_payload(const Envelope& envelope) {
    return yv::auth::base64_decode(envelope.payload);
}

static EVP_PKEY* load_private_key_from_pem(const std::string& pem) {
    BIO* bio = BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size()));
    if (!bio) return nullptr;
    EVP_PKEY* pkey = PEM_read_bio_PrivateKey(bio, nullptr, nullptr, nullptr);
    BIO_free(bio);
    return pkey;
}

static EVP_PKEY* load_public_key_from_pem(const std::string& pem) {
    BIO* bio = BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size()));
    if (!bio) return nullptr;

    EVP_PKEY* pkey = nullptr;
    if (pem.find("BEGIN CERTIFICATE") != std::string::npos) {
        X509* cert = PEM_read_bio_X509(bio, nullptr, nullptr, nullptr);
        if (cert) {
            pkey = X509_get_pubkey(cert);
            X509_free(cert);
        }
    } else {
        pkey = PEM_read_bio_PUBKEY(bio, nullptr, nullptr, nullptr);
    }
    BIO_free(bio);
    return pkey;
}

Envelope create_dsse_envelope(const std::string& private_key_pem,
                              std::string_view statement,
                              std::string_view payload_type) {
    std::string pae = create_dsse_pae(payload_type, statement);

    EVP_PKEY* pkey = load_private_key_from_pem(private_key_pem);
    if (!pkey) {
        throw SigningError(SigningError::Kind::GenerateKey,
                           "Failed to load ephemeral private key for DSSE signing");
    }

    EVP_MD_CTX* mctx = EVP_MD_CTX_new();
    if (!mctx) {
        EVP_PKEY_free(pkey);
        throw SigningError(SigningError::Kind::Sign, "Failed to allocate EVP_MD_CTX");
    }

    if (EVP_DigestSignInit(mctx, nullptr, EVP_sha256(), nullptr, pkey) != 1 ||
        EVP_DigestSignUpdate(mctx, pae.data(), pae.size()) != 1) {
        EVP_MD_CTX_free(mctx);
        EVP_PKEY_free(pkey);
        throw SigningError(SigningError::Kind::Sign, "Failed to initialize DSSE ECDSA signing");
    }

    std::size_t sig_len = 0;
    if (EVP_DigestSignFinal(mctx, nullptr, &sig_len) != 1) {
        EVP_MD_CTX_free(mctx);
        EVP_PKEY_free(pkey);
        throw SigningError(SigningError::Kind::Sign, "Failed to measure DSSE signature length");
    }

    std::vector<uint8_t> sig(sig_len);
    if (EVP_DigestSignFinal(mctx, sig.data(), &sig_len) != 1) {
        EVP_MD_CTX_free(mctx);
        EVP_PKEY_free(pkey);
        throw SigningError(SigningError::Kind::Sign, "Failed to sign DSSE envelope");
    }
    sig.resize(sig_len);

    EVP_MD_CTX_free(mctx);
    EVP_PKEY_free(pkey);

    Envelope env;
    env.payload = yv::auth::base64_encode(statement);
    env.payload_type = std::string(payload_type);
    env.signatures.push_back(Signature{
        yv::auth::base64_encode(std::string_view(reinterpret_cast<const char*>(sig.data()), sig.size()))
    });
    return env;
}

bool verify_dsse_envelope(const std::string& public_key_or_cert_pem,
                          const Envelope& envelope,
                          std::optional<std::string_view> expected_payload_type) {
    if (expected_payload_type.has_value() && envelope.payload_type != *expected_payload_type) {
        return false;
    }
    if (envelope.signatures.empty()) return false;

    auto statement = decode_envelope_payload(envelope);
    if (!statement) return false;

    auto sig_b64 = yv::auth::base64_decode(envelope.signatures[0].sig);
    if (!sig_b64) return false;

    std::string pae = create_dsse_pae(envelope.payload_type, *statement);

    EVP_PKEY* pkey = load_public_key_from_pem(public_key_or_cert_pem);
    if (!pkey) return false;

    EVP_MD_CTX* mctx = EVP_MD_CTX_new();
    if (!mctx) {
        EVP_PKEY_free(pkey);
        return false;
    }

    bool ok = false;
    if (EVP_DigestVerifyInit(mctx, nullptr, EVP_sha256(), nullptr, pkey) == 1 &&
        EVP_DigestVerifyUpdate(mctx, pae.data(), pae.size()) == 1 &&
        EVP_DigestVerifyFinal(mctx,
                              reinterpret_cast<const unsigned char*>(sig_b64->data()),
                              sig_b64->size()) == 1) {
        ok = true;
    }

    EVP_MD_CTX_free(mctx);
    EVP_PKEY_free(pkey);
    return ok;
}

// ============================================================================
// TransparencyLogEntry & Rekor v1 conversion
// ============================================================================

nlohmann::json InclusionProof::to_json() const {
    return nlohmann::json{
        {"logIndex", log_index},
        {"treeSize", tree_size},
        {"rootHash", root_hash},
        {"hashes", hashes},
        {"checkpoint", nlohmann::json{{"envelope", checkpoint_envelope}}},
    };
}

InclusionProof InclusionProof::from_json(const nlohmann::json& j) {
    InclusionProof p;
    if (!j.is_object()) return p;
    if (auto it = j.find("logIndex"); it != j.end() && it->is_string()) p.log_index = it->get<std::string>();
    if (auto it = j.find("treeSize"); it != j.end() && it->is_string()) p.tree_size = it->get<std::string>();
    if (auto it = j.find("rootHash"); it != j.end() && it->is_string()) p.root_hash = it->get<std::string>();
    if (auto it = j.find("hashes"); it != j.end() && it->is_array()) {
        for (const auto& h : *it) {
            if (h.is_string()) p.hashes.push_back(h.get<std::string>());
        }
    }
    if (auto it = j.find("checkpoint"); it != j.end() && it->is_object()) {
        if (auto env = it->find("envelope"); env != it->end() && env->is_string()) {
            p.checkpoint_envelope = env->get<std::string>();
        }
    }
    return p;
}

nlohmann::json TransparencyLogEntry::to_json() const {
    return nlohmann::json{
        {"logIndex", log_index},
        {"logId", nlohmann::json{{"keyId", log_id_key_id}}},
        {"kindVersion", nlohmann::json{{"kind", kind}, {"version", version}}},
        {"integratedTime", integrated_time},
        {"inclusionPromise", nlohmann::json{{"signedEntryTimestamp", signed_entry_timestamp}}},
        {"inclusionProof", inclusion_proof.to_json()},
        {"canonicalizedBody", canonicalized_body},
    };
}

TransparencyLogEntry TransparencyLogEntry::from_json(const nlohmann::json& j) {
    TransparencyLogEntry e;
    if (!j.is_object()) return e;
    if (auto it = j.find("logIndex"); it != j.end() && it->is_string()) e.log_index = it->get<std::string>();
    if (auto it = j.find("logId"); it != j.end() && it->is_object()) {
        if (auto kid = it->find("keyId"); kid != it->end() && kid->is_string()) {
            e.log_id_key_id = kid->get<std::string>();
        }
    }
    if (auto it = j.find("kindVersion"); it != j.end() && it->is_object()) {
        if (auto k = it->find("kind"); k != it->end() && k->is_string()) e.kind = k->get<std::string>();
        if (auto v = it->find("version"); v != it->end() && v->is_string()) e.version = v->get<std::string>();
    }
    if (auto it = j.find("integratedTime"); it != j.end() && it->is_string()) {
        e.integrated_time = it->get<std::string>();
    }
    if (auto it = j.find("inclusionPromise"); it != j.end() && it->is_object()) {
        if (auto ts = it->find("signedEntryTimestamp"); ts != it->end() && ts->is_string()) {
            e.signed_entry_timestamp = ts->get<std::string>();
        }
    }
    if (auto it = j.find("inclusionProof"); it != j.end() && it->is_object()) {
        e.inclusion_proof = InclusionProof::from_json(*it);
    }
    if (auto it = j.find("canonicalizedBody"); it != j.end() && it->is_string()) {
        e.canonicalized_body = it->get<std::string>();
    }
    return e;
}

std::optional<TransparencyLogEntry> parse_rekor_v1_entries(
    const nlohmann::json& rekor_response,
    std::string* error_out) {
    if (!rekor_response.is_object()) {
        if (error_out) *error_out = "Invalid Rekor response";
        return std::nullopt;
    }
    // Rekor returns a map of entry_id -> LogEntry; expect exactly one entry.
    if (rekor_response.size() != 1) {
        if (error_out) *error_out = "Expected one Rekor entry, got " + std::to_string(rekor_response.size());
        return std::nullopt;
    }

    const auto& entry = rekor_response.begin().value();
    if (!entry.is_object()) {
        if (error_out) *error_out = "Invalid Rekor DSSE entry";
        return std::nullopt;
    }

    auto body_it = entry.find("body");
    auto log_id_it = entry.find("logID");
    auto log_index_it = entry.find("logIndex");
    auto integrated_it = entry.find("integratedTime");
    auto ver_it = entry.find("verification");

    auto is_non_neg_int = [](const nlohmann::json& v) -> bool {
        return v.is_number_unsigned() || (v.is_number_integer() && v.get<int64_t>() >= 0);
    };

    if (body_it == entry.end() || !body_it->is_string() ||
        log_id_it == entry.end() || !log_id_it->is_string() ||
        log_index_it == entry.end() || !is_non_neg_int(*log_index_it) ||
        integrated_it == entry.end() || !integrated_it->is_number_integer() ||
        ver_it == entry.end() || !ver_it->is_object()) {
        if (error_out) *error_out = "Invalid Rekor DSSE entry";
        return std::nullopt;
    }

    TransparencyLogEntry out;
    out.log_index = std::to_string(log_index_it->get<uint64_t>());
    out.integrated_time = std::to_string(integrated_it->get<int64_t>());
    out.kind = "dsse";
    out.version = "0.0.1";
    out.canonicalized_body = body_it->get<std::string>();

    auto log_id_b64 = hex_digest_to_base64(log_id_it->get<std::string>());
    if (!log_id_b64) {
        if (error_out) *error_out = "Invalid hexadecimal digest in `logID` in Rekor response";
        return std::nullopt;
    }
    out.log_id_key_id = std::move(*log_id_b64);

    auto set_it = ver_it->find("signedEntryTimestamp");
    if (set_it == ver_it->end() || !set_it->is_string()) {
        if (error_out) *error_out = "Invalid Rekor DSSE entry";
        return std::nullopt;
    }
    out.signed_entry_timestamp = set_it->get<std::string>();

    auto proof_it = ver_it->find("inclusionProof");
    if (proof_it == ver_it->end() || !proof_it->is_object()) {
        if (error_out) *error_out = "Invalid Rekor DSSE entry";
        return std::nullopt;
    }
    const auto& proof = *proof_it;

    auto pli = proof.find("logIndex");
    auto pts = proof.find("treeSize");
    auto prh = proof.find("rootHash");
    auto ph = proof.find("hashes");
    auto pck = proof.find("checkpoint");
    if (pli == proof.end() || !is_non_neg_int(*pli) ||
        pts == proof.end() || !is_non_neg_int(*pts) ||
        prh == proof.end() || !prh->is_string() ||
        ph == proof.end() || !ph->is_array() ||
        pck == proof.end() || !pck->is_string()) {
        if (error_out) *error_out = "Invalid Rekor DSSE entry";
        return std::nullopt;
    }
    out.inclusion_proof.log_index = std::to_string(pli->get<uint64_t>());
    out.inclusion_proof.tree_size = std::to_string(pts->get<uint64_t>());
    auto root_b64 = hex_digest_to_base64(prh->get<std::string>());
    if (!root_b64) {
        if (error_out) *error_out = "Invalid hexadecimal digest in `verification.inclusionProof.rootHash` in Rekor response";
        return std::nullopt;
    }
    out.inclusion_proof.root_hash = std::move(*root_b64);
    for (const auto& h : *ph) {
        if (!h.is_string()) {
            if (error_out) *error_out = "Invalid hexadecimal digest in `verification.inclusionProof.hashes` in Rekor response";
            return std::nullopt;
        }
        auto hb = hex_digest_to_base64(h.get<std::string>());
        if (!hb) {
            if (error_out) *error_out = "Invalid hexadecimal digest in `verification.inclusionProof.hashes` in Rekor response";
            return std::nullopt;
        }
        out.inclusion_proof.hashes.push_back(std::move(*hb));
    }
    out.inclusion_proof.checkpoint_envelope = pck->get<std::string>();
    return out;
}

// ============================================================================
// VerificationMaterial & PEP 740 Attestation
// ============================================================================

nlohmann::json VerificationMaterial::to_json() const {
    nlohmann::json entries = nlohmann::json::array();
    for (const auto& e : transparency_entries) {
        entries.push_back(e.to_json());
    }
    return nlohmann::json{
        {"certificate", certificate},
        {"transparency_entries", std::move(entries)},
    };
}

VerificationMaterial VerificationMaterial::from_json(const nlohmann::json& j) {
    VerificationMaterial vm;
    if (!j.is_object()) return vm;
    if (auto it = j.find("certificate"); it != j.end()) {
        if (it->is_string()) {
            vm.certificate = it->get<std::string>();
        } else if (it->is_object()) {
            // Sigstore bundle format: certificate.rawBytes
            if (auto raw = it->find("rawBytes"); raw != it->end() && raw->is_string()) {
                vm.certificate = raw->get<std::string>();
            }
        }
    }
    if (auto it = j.find("transparency_entries"); it != j.end() && it->is_array()) {
        for (const auto& item : *it) {
            vm.transparency_entries.push_back(TransparencyLogEntry::from_json(item));
        }
    }
    return vm;
}

nlohmann::json Attestation::to_json() const {
    return nlohmann::json{
        {"version", version},
        {"verification_material", verification_material.to_json()},
        {"envelope", envelope.to_json()},
    };
}

Attestation Attestation::from_json(const nlohmann::json& j) {
    Attestation a;
    if (!j.is_object()) return a;
    if (auto it = j.find("version"); it != j.end() && it->is_number_integer()) {
        a.version = it->get<int>();
    }
    if (auto it = j.find("verification_material"); it != j.end()) {
        a.verification_material = VerificationMaterial::from_json(*it);
    }
    if (auto it = j.find("envelope"); it != j.end()) {
        a.envelope = Envelope::from_json(*it);
    }
    return a;
}

Attestation Attestation::parse(std::string_view json_str) {
    return from_json(nlohmann::json::parse(json_str));
}

// ============================================================================
// in-toto Statement builders
// ============================================================================

std::string build_intoto_statement(std::string_view filename,
                                   std::string_view sha256_digest,
                                   std::string_view predicate_type,
                                   const nlohmann::json& predicate) {
    nlohmann::json stmt{
        {"_type", std::string(INTOTO_STATEMENT_V1)},
        {"subject", nlohmann::json::array({nlohmann::json{
            {"name", std::string(filename)},
            {"digest", nlohmann::json{{"sha256", std::string(sha256_digest)}}},
        }})},
        {"predicateType", std::string(predicate_type)},
        {"predicate", predicate},
    };
    return stmt.dump();
}

std::string build_publish_statement(std::string_view filename,
                                    std::string_view sha256_digest,
                                    std::string_view predicate_type) {
    return build_intoto_statement(filename, sha256_digest, predicate_type, nlohmann::json::object());
}

// ============================================================================
// Bundle
// ============================================================================

nlohmann::json Bundle::to_json() const {
    nlohmann::json j = nlohmann::json::object();
    j["mediaType"] = media_type;
    if (verification_material.has_value()) {
        nlohmann::json vm = nlohmann::json::object();
        if (!verification_material->certificate.empty()) {
            vm["certificate"] = nlohmann::json{{"rawBytes", verification_material->certificate}};
        }
        if (!verification_material->transparency_entries.empty()) {
            nlohmann::json tles = nlohmann::json::array();
            for (const auto& t : verification_material->transparency_entries) {
                tles.push_back(t.to_json());
            }
            vm["tlogEntries"] = std::move(tles);
        }
        j["verificationMaterial"] = std::move(vm);
    }
    if (dsse_envelope.has_value()) {
        if (dsse_envelope->signatures.size() == 1) {
            j["dsseEnvelope"] = dsse_envelope->to_json();
        } else {
            nlohmann::json sigs = nlohmann::json::array();
            for (const auto& s : dsse_envelope->signatures) {
                sigs.push_back(nlohmann::json{{"sig", s.sig}});
            }
            j["dsseEnvelope"] = nlohmann::json{
                {"payload", dsse_envelope->payload},
                {"payloadType", dsse_envelope->payload_type},
                {"signatures", std::move(sigs)},
            };
        }
    }
    if (!attestations.empty()) {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& a : attestations) {
            arr.push_back(a.to_json());
        }
        j["attestations"] = std::move(arr);
    }
    return j;
}

Bundle Bundle::from_json(const nlohmann::json& j) {
    Bundle b;
    if (!j.is_object()) return b;
    if (auto it = j.find("mediaType"); it != j.end() && it->is_string()) {
        b.media_type = it->get<std::string>();
    }
    if (auto it = j.find("verificationMaterial"); it != j.end() && it->is_object()) {
        VerificationMaterial vm;
        if (auto cert = it->find("certificate"); cert != it->end() && cert->is_object()) {
            if (auto raw = cert->find("rawBytes"); raw != cert->end() && raw->is_string()) {
                vm.certificate = raw->get<std::string>();
            }
        }
        if (auto tles = it->find("tlogEntries"); tles != it->end() && tles->is_array()) {
            for (const auto& item : *tles) {
                vm.transparency_entries.push_back(TransparencyLogEntry::from_json(item));
            }
        }
        b.verification_material = std::move(vm);
    }
    if (auto it = j.find("dsseEnvelope"); it != j.end() && it->is_object()) {
        b.dsse_envelope = Envelope::from_json(*it);
    }
    if (auto it = j.find("attestations"); it != j.end() && it->is_array()) {
        for (const auto& item : *it) {
            b.attestations.push_back(Attestation::from_json(item));
        }
    }
    return b;
}

Bundle Bundle::parse(std::string_view json_str) {
    return from_json(nlohmann::json::parse(json_str));
}

// ============================================================================
// Publisher mapping
// ============================================================================

std::optional<Publisher> publisher_from_issuer(std::string_view issuer) {
    if (issuer == "https://token.actions.githubusercontent.com") return Publisher::GitHub;
    if (issuer == "https://gitlab.com") return Publisher::GitLab;
    if (issuer == "https://accounts.google.com") return Publisher::Google;
    if (issuer == "https://platform.activestate.com") return Publisher::ActiveState;
    return std::nullopt;
}

std::string publisher_issuer(Publisher publisher) {
    switch (publisher) {
        case Publisher::GitHub: return "https://token.actions.githubusercontent.com";
        case Publisher::GitLab: return "https://gitlab.com";
        case Publisher::Google: return "https://accounts.google.com";
        case Publisher::ActiveState: return "https://platform.activestate.com";
    }
    return "";
}

std::string publisher_name(Publisher publisher) {
    switch (publisher) {
        case Publisher::GitHub: return "GitHub";
        case Publisher::GitLab: return "GitLab";
        case Publisher::Google: return "Google";
        case Publisher::ActiveState: return "ActiveState";
    }
    return "";
}

// ============================================================================
// SigstoreToken & SignedStatement
// ============================================================================

SigstoreToken SigstoreToken::parse(std::string_view token) {
    // Trim surrounding whitespace like HTTP bearer token handling.
    while (!token.empty() && static_cast<unsigned char>(token.front()) <= 0x20) token.remove_prefix(1);
    while (!token.empty() && static_cast<unsigned char>(token.back()) <= 0x20) token.remove_suffix(1);

    std::string claims_json;
    try {
        claims_json = yv::auth::decode_oidc_token_json(token);
    } catch (const yv::auth::OidcTokenError& e) {
        throw SigningError(SigningError::Kind::TokenFormat,
                           std::string("Failed to decode the Sigstore identity token: ") + e.what());
    }

    try {
        auto j = nlohmann::json::parse(claims_json);
        auto it = j.find("aud");
        if (it == j.end() || !it->is_string() || it->get<std::string>() != SIGSTORE_AUDIENCE) {
            throw SigningError(SigningError::Kind::TokenAudience,
                               "The OIDC token audience must be `sigstore`");
        }
    } catch (const SigningError&) {
        throw;
    } catch (const std::exception& e) {
        throw SigningError(
            SigningError::Kind::TokenFormat,
            std::string("Failed to decode the Sigstore identity token: expected `aud` to be the string `sigstore`: ") + e.what());
    }

    return SigstoreToken(std::string(token));
}

Attestation SignedStatement::to_attestation() const {
    Attestation att;
    att.version = 1;
    att.verification_material.certificate = certificate;
    if (!transparency_entry.is_null()) {
        att.verification_material.transparency_entries.push_back(
            TransparencyLogEntry::from_json(transparency_entry));
    }
    att.envelope.payload = payload;
    att.envelope.payload_type = std::string(DSSE_PAYLOAD_TYPE);
    att.envelope.signatures.push_back(Signature{signature});
    return att;
}

} // namespace yv::sigstore
