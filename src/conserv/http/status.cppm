export module conserv.http:status;

import std;


namespace conserv::http {


/// @brief Стандартные коды состояния HTTP-ответов (RFC 9110).
export
enum class status : std::uint16_t {
  // 1xx Informational
  continue_           = 100, ///< 100 Continue
  switching_protocols = 101, ///< 101 Switching Protocols

  // 2xx Success
  ok                  = 200, ///< 200 OK
  created             = 201, ///< 201 Created
  accepted            = 202, ///< 202 Accepted
  no_content          = 204, ///< 204 No Content
  partial_content     = 206, ///< 206 Partial Content

  // 3xx Redirection
  moved_permanently   = 301, ///< 301 Moved Permanently
  found               = 302, ///< 302 Found
  see_other           = 303, ///< 303 See Other
  not_modified        = 304, ///< 304 Not Modified
  temporary_redirect  = 307, ///< 307 Temporary Redirect
  permanent_redirect  = 308, ///< 308 Permanent Redirect

  // 4xx Client Error
  bad_request         = 400, ///< 400 Bad Request
  unauthorized        = 401, ///< 401 Unauthorized
  forbidden           = 403, ///< 403 Forbidden
  not_found           = 404, ///< 404 Not Found
  method_not_allowed  = 405, ///< 405 Method Not Allowed
  request_timeout     = 408, ///< 408 Request Timeout
  conflict            = 409, ///< 409 Conflict
  gone                = 410, ///< 410 Gone
  length_required     = 411, ///< 411 Length Required
  payload_too_large   = 413, ///< 413 Content Too Large
  uri_too_long        = 414, ///< 414 URI Too Long
  unsupported_media   = 415, ///< 415 Unsupported Media Type
  too_many_requests   = 429, ///< 429 Too Many Requests

  // 5xx Server Error
  internal_error      = 500, ///< 500 Internal Server Error
  not_implemented     = 501, ///< 501 Not Implemented
  bad_gateway         = 502, ///< 502 Bad Gateway
  service_unavailable = 503, ///< 503 Service Unavailable
  gateway_timeout     = 504  ///< 504 Gateway Timeout
};


} // namespace conserv::http
