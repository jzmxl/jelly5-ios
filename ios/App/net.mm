/* Jelly5 for iPhone. SPDX-License-Identifier: GPL-3.0-or-later
 * jf_http.h, port_fetch and jf_ws.h on the phone's own network stack. */
#include "jf/jf_http.h"
#include "jf/jf_ws.h"
#include "platform.h"
#import <Foundation/Foundation.h>
#include <arpa/inet.h>
#include <cstdlib>
#include <cstring>

/* A server at home often signs its own certificate: taken on a private address, and
 * nowhere else. */
static bool at_home(NSString *host)
{
    if ([host hasSuffix:@".local"] || [host hasSuffix:@".lan"] || [host hasSuffix:@".home.arpa"])
        return true;
    struct in_addr a;
    if (inet_pton(AF_INET, host.UTF8String, &a) != 1)
        return false;
    const uint32_t ip = ntohl(a.s_addr);
    return ip >> 24 == 10 || ip >> 24 == 127 || ip >> 20 == 0xac1 || ip >> 16 == 0xc0a8 || ip >> 22 == 0x191;
}

@interface Net : NSObject <NSURLSessionDataDelegate, NSURLSessionWebSocketDelegate>
@end
@implementation Net
- (void)URLSession:(NSURLSession *)s
              task:(NSURLSessionTask *)t
    didReceiveChallenge:(NSURLAuthenticationChallenge *)c
      completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition, NSURLCredential *))done
{
    NSURLProtectionSpace *p = c.protectionSpace;
    if ([p.authenticationMethod isEqualToString:NSURLAuthenticationMethodServerTrust] && p.serverTrust && at_home(p.host))
        done(NSURLSessionAuthChallengeUseCredential, [NSURLCredential credentialForTrust:p.serverTrust]);
    else
        done(NSURLSessionAuthChallengePerformDefaultHandling, nil);
}
@end

static NSURLSession *session()
{
    static NSURLSession *s;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
      NSURLSessionConfiguration *c = NSURLSessionConfiguration.ephemeralSessionConfiguration;
      c.HTTPCookieStorage = nil;   /* Jelly5 keeps its own */
      c.HTTPShouldSetCookies = NO;
      c.URLCache = nil;
      c.HTTPMaximumConnectionsPerHost = 8;
      c.timeoutIntervalForResource = 120;
      s = [NSURLSession sessionWithConfiguration:c delegate:[Net new] delegateQueue:nil];
    });
    return s;
}

static NSURL *to_url(const char *u)
{
    NSString *t = @(u);
    if (!t.length)
        return nil;
    NSURL *r = [NSURL URLWithString:t];
    if (!r)   /* a space or an accent in it */
        r = [NSURL URLWithString:[t stringByAddingPercentEncodingWithAllowedCharacters:NSCharacterSet.URLFragmentAllowedCharacterSet]];
    return r;
}

static void add_headers(NSMutableURLRequest *q, const std::vector<std::string> &headers)
{
    for (const std::string &h : headers) {
        const size_t c = h.find(':');
        if (c == std::string::npos)
            continue;
        const size_t v = h.find_first_not_of(' ', c + 1);
        NSString *name = @(h.substr(0, c).c_str()), *value = @(v == std::string::npos ? "" : h.substr(v).c_str());
        if (name && value)
            [q setValue:value forHTTPHeaderField:name];
    }
}

/* One request, waited for on this (never the main) thread. */
static NSData *ask(NSURLRequest *q, int timeout_s, NSHTTPURLResponse **response, NSError **error)
{
    __block NSData *data = nil;
    __block NSURLResponse *r = nil;
    __block NSError *e = nil;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    NSURLSessionDataTask *t = [session() dataTaskWithRequest:q
                                           completionHandler:^(NSData *d, NSURLResponse *re, NSError *er) {
                                             data = d, r = re, e = er;
                                             dispatch_semaphore_signal(done);
                                           }];
    [t resume];
    if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(timeout_s + 1) * NSEC_PER_SEC))) {
        [t cancel];
        dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
    }
    *response = [r isKindOfClass:NSHTTPURLResponse.class] ? (NSHTTPURLResponse *)r : nil;
    *error = e;
    return data;
}

namespace jf {
HttpResponse http_request(const std::string &method, const std::string &url, const std::vector<std::string> &headers,
                          const std::string &body, int timeout_s)
{
    HttpResponse res;
    @autoreleasepool {
        NSURL *u = to_url(url.c_str());
        if (!u) {
            res.error = "bad address";
            return res;
        }
        NSMutableURLRequest *q = [NSMutableURLRequest requestWithURL:u
                                                         cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                                     timeoutInterval:std::max(1, timeout_s)];
        q.HTTPMethod = @(method.c_str());
        if (!body.empty()) {
            q.HTTPBody = [NSData dataWithBytes:body.data() length:body.size()];
            [q setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
        }
        add_headers(q, headers);
        NSHTTPURLResponse *r = nil;
        NSError *e = nil;
        NSData *d = ask(q, std::max(1, timeout_s), &r, &e);
        if (r && !e) {
            res.status = (int)r.statusCode;
            if (d.length)
                res.body.assign((const char *)d.bytes, d.length);
            for (NSHTTPCookie *c in [NSHTTPCookie cookiesWithResponseHeaderFields:r.allHeaderFields forURL:u])
                res.cookies.push_back(std::string(c.name.UTF8String) + "=" + c.value.UTF8String + "; Path=" +
                                      (c.path ? c.path.UTF8String : "/"));
        } else {
            res.error = e ? e.localizedDescription.UTF8String : "no answer";
        }
    }
    /* As the PS5's client answers (app/tests/host/jf_http_curl.cpp): any 2xx is 200, and an
     * error comes folded and without its body. */
    if (res.status >= 200 && res.status < 300) {
        res.status = 200;
    } else if (res.status >= 400) {
        if (res.status >= 500)
            res.status = 500;
        else if (res.status != 400 && res.status != 401 && res.status != 403 && res.status != 404)
            res.status = 499;
        res.error = "HTTP error " + std::to_string(res.status);
        res.body.clear();
        res.cookies.clear();
    }
    return res;
}
} // namespace jf

extern "C" uint8_t *port_fetch(const char *url, size_t *len, int timeout, size_t max)
{
    @autoreleasepool {
        NSURL *u = to_url(url);
        if (!u)
            return nullptr;
        NSMutableURLRequest *q = [NSMutableURLRequest requestWithURL:u];
        q.timeoutInterval = timeout;
        [q setValue:@"image/webp,image/jpeg,image/png,image/*;q=0.8" forHTTPHeaderField:@"Accept"];
        NSHTTPURLResponse *r = nil;
        NSError *e = nil;
        NSData *d = ask(q, timeout, &r, &e);
        if (e || r.statusCode < 200 || r.statusCode > 299 || !d.length || d.length > max)
            return nullptr;
        uint8_t *p = (uint8_t *)std::malloc(d.length);
        if (p)
            std::memcpy(p, d.bytes, d.length), *len = d.length;
        return p;
    }
}

/* ---- the server's socket ------------------------------------------------------------------ */

namespace jf {
struct PhoneSocket {
    NSURLSessionWebSocketTask *task;
    NSCondition *lock;
    NSMutableArray<NSString *> *in;
    bool gone = false;
};
static void listen(PhoneSocket *s)
{   /* what arrives is kept until recv() asks; the blocks hold the parts, not the struct */
    NSURLSessionWebSocketTask *task = s->task;
    NSCondition *lock = s->lock;
    NSMutableArray<NSString *> *in = s->in;
    __block __weak void (^again)(void);
    void (^next)(void) = ^{
      void (^self_)(void) = again;
      [task receiveMessageWithCompletionHandler:^(NSURLSessionWebSocketMessage *m, NSError *e) {
        [lock lock];
        if (e)
            [in addObject:@"\x01gone"];
        else if (m.string)
            [in addObject:m.string];
        [lock signal];
        [lock unlock];
        if (!e && self_)
            self_();
      }];
    };
    again = next;
    next();
}
bool WebSocket::open(const std::string &url, const std::vector<std::string> &headers, std::string *error)
{
    close();
    @autoreleasepool {
        std::string w = url;
        if (w.compare(0, 4, "http") == 0)
            w.replace(0, 4, "ws");
        NSURL *u = to_url(w.c_str());
        if (!u) {
            if (error) *error = "bad address";
            return false;
        }
        NSMutableURLRequest *q = [NSMutableURLRequest requestWithURL:u];
        q.timeoutInterval = 15;
        add_headers(q, headers);
        m_socket = new PhoneSocket{[session() webSocketTaskWithRequest:q], [NSCondition new], [NSMutableArray new]};
        m_socket->task.maximumMessageSize = 16 * 1024 * 1024;
        [m_socket->task resume];
        /* Open once the server answers a ping. */
        __block NSError *e = nil;
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        [m_socket->task sendPingWithPongReceiveHandler:^(NSError *er) { e = er; dispatch_semaphore_signal(done); }];
        const bool late = dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 15 * (int64_t)NSEC_PER_SEC)) != 0;
        if (late || e) {
            if (error) *error = e ? e.localizedDescription.UTF8String : "no answer";
            close();
            return false;
        }
        listen(m_socket);
    }
    return true;
}
bool WebSocket::send_text(const std::string &text)
{
    if (!m_socket || m_socket->gone)
        return false;
    @autoreleasepool {
        NSString *t = @(text.c_str());
        __block NSError *e = nil;
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        [m_socket->task sendMessage:[[NSURLSessionWebSocketMessage alloc] initWithString:t ?: @""]
                  completionHandler:^(NSError *er) { e = er; dispatch_semaphore_signal(done); }];
        return !dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 10 * (int64_t)NSEC_PER_SEC)) && !e;
    }
}
int WebSocket::recv(std::string *out, int timeout_ms)
{
    if (!m_socket || m_socket->gone)
        return -1;
    @autoreleasepool {
        NSDate *until = [NSDate dateWithTimeIntervalSinceNow:timeout_ms / 1000.0];
        NSString *m = nil;
        [m_socket->lock lock];
        while (!m_socket->in.count && [m_socket->lock waitUntilDate:until]) {}
        if (m_socket->in.count) {
            m = m_socket->in.firstObject;
            [m_socket->in removeObjectAtIndex:0];
        }
        [m_socket->lock unlock];
        if (!m)
            return 0;
        if ([m isEqualToString:@"\x01gone"]) {
            m_socket->gone = true;
            return -1;
        }
        *out = m.UTF8String;
        return 1;
    }
}
void WebSocket::close()
{
    if (!m_socket)
        return;
    [m_socket->task cancelWithCloseCode:NSURLSessionWebSocketCloseCodeNormalClosure reason:nil];
    delete m_socket;
    m_socket = nullptr;
}
} // namespace jf
