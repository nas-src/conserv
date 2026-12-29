export module conserv.http:error;

import std;
import conserv;


namespace conserv::http {


export
class bad_request_error : public system_error {
public:
  bad_request_error(std::string_view what, std::source_location loc = std::source_location::current())
    : system_error(std::errc::protocol_error, what, loc) {
  }
};


} // namespace conserv::http