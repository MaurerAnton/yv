#pragma once

// yv-client: зонтичный заголовок HTTP-клиента для работы с PyPI и другими реестрами
// (порт uv-client 0.14.0, пространство имён yv::client).
// Экспортирует модульные заголовки из yv/client/*.hpp и обеспечивает обратную совместимость.

#include "yv/client/http_cache.hpp"
#include "yv/client/retry.hpp"
#include "yv/client/tls.hpp"
#include "yv/client/html.hpp"
#include "yv/client/linehaul.hpp"
#include "yv/client/registry_client.hpp"
#include "yv/client/cached_client.hpp"

namespace yv::client {

// Все основные классы и типы доступны через #include "yv/client.hpp":
//   - RegistryClient (registry_client.hpp)
//   - CachedClient, PypiClient (cached_client.hpp)
//   - FlatIndex, FlatIndexClient (registry_client.hpp)
//   - Connectivity, Linehaul, BaseClient, HttpRequest, HttpResponse, HttpError (linehaul.hpp)
//   - CachePolicy, HttpCache, HttpCacheEntry, HttpCacheRangeCache (http_cache.hpp)
//   - RetryPolicy, RetryDecision, RetryState, parse_retry_after, parse_http_date (retry.hpp)
//   - TlsConfig, Certificates (tls.hpp)
//   - SimpleDetailHTML, SimpleDetailJson, parse_simple_html, parse_simple_json (html.hpp)

} // namespace yv::client
