#pragma once
#include <functional>

#include "FS.h"
#include "WiFiClient.h"

#define HTTP_CODE_OK 200

namespace fake {
struct Reply {
  int code = 404;
  std::string body;
  int contentLength = -2;              // -2 = the true length; -1 = not sent
};
struct Request { std::string url, userAgent, user, password; bool tls; };
inline std::function<Reply(const std::string &url)> web;   // unset = every request fails
inline std::vector<Request> requests;
}  // namespace fake

class HTTPClient {
 public:
  bool begin(WiFiClient &c, const char *url) {
    c_ = &c;
    rq_ = {url, "", "", "", c.secure()};
    return !strncmp(url, "http", 4);
  }
  void setUserAgent(const char *ua) { rq_.userAgent = ua; }
  void setAuthorization(const char *u, const char *p) { rq_.user = u; rq_.password = p; }
  void addHeader(const char *, const char *) {}
  void setTimeout(uint32_t) {}
  int GET() {
    fake::requests.push_back(rq_);
    // The wrong kind of client for the scheme cannot complete a handshake.
    if (!fake::web || rq_.tls != (rq_.url.compare(0, 8, "https://") == 0)) return -1;
    if (!c_->handshake()) return -1;
    rp_ = fake::web(rq_.url);
    c_->body = rp_.body;
    c_->pos = 0;
    return rp_.code;
  }
  int getSize() const { return rp_.contentLength == -2 ? (int)rp_.body.size() : rp_.contentLength; }
  String getString() const { return String(rp_.body); }
  WiFiClient *getStreamPtr() { return c_; }
  bool connected() const { return c_ && c_->available() > 0; }
  // The real one mallocs 4 KB, which the board does not have while TLS is open.
  int writeToStream(Stream *s) { return rq_.tls ? -8 : (int)s->write((const uint8_t *)rp_.body.data(), rp_.body.size()); }
  void end() {}

 private:
  WiFiClient *c_ = nullptr;
  fake::Request rq_;
  fake::Reply rp_;
};
