# `routing` package

Routing for `network/http_server`.
A program writes its routes as a `union` and one pure function, `endpoint_at`,
from a path's segments to the methods that path answers. `routed` derives 404,
405 with `Allow`, `HEAD` and `OPTIONS` from that function, and the program
matches its own union, so a route without a handler is a compile error.

## Installing

`routing` is pure and requires no permissions. Declare it in `blorp.toml` using
the URL and pinned `sha256:` hash from the
[`routing` GitHub Releases](https://github.com/kablorp/blorp/releases?q=routing-v)
(or the repository's [package catalog](https://github.com/kablorp/blorp/blob/main/packages/README.md)):

```toml
[dependencies]
routing = { from = "https://github.com/kablorp/blorp/releases/download/routing-v0.0.1/routing-0.0.1.blorpkg", hash = "sha256:<digest-from-release>" }

[programs.server]
main = "server.brp"
dependencies = ["routing"]
restrict_to = ["Console", "Network(network/tcp.listener)", "Clock"]

[tests.unit]
paths = ["server.test.brp"]
dependencies = ["routing"]
```

Fetch the verified archive once and run offline:

```sh
blorp dep install
blorp run --program server 8080
```

## A whole program

Run it with `blorp run --program server PORT`.

```blorp
import:
    bytes: Bytes, String methods
    console/output: print_error
    list: List methods
    network/http:
        GET,
        POST,
        OK,
        NOT_FOUND,
        INTERNAL_SERVER_ERROR,
        Field,
        Response,
        Status,
        to_fields
    network/http_server: DEFAULT_SERVER_SETTINGS, Request, serve_http_at
    network/ip_address: LOOPBACK_IPV4
    path: Path, SegmentError, join_segment, to_path
    routing: Endpoint, Routed(Found, Answered), on, routed


union Route:
    OrderList
    OrderCreate
    OrderLine(Int, Int)
    Static(List[String])


pure func endpoint_at(path: List[String]) -> Option[Endpoint[Route]]:
    match path:
        ["orders"]:
            Some(on(GET, OrderList).and_on(POST, OrderCreate))
        ["orders", order, "lines", line]:
            match (order.parse_int(), line.parse_int()):
                (Some(order_number), Some(line_number)):
                    Some(on(GET, OrderLine(order_number, line_number)))
                _:
                    None
        ["static", ...rest]:
            Some(on(GET, Static(rest)))
        _:
            None


func answer(request: Request) -> Response:
    match request.routed(endpoint_at):
        Found(OrderList):
            -- A handler that needs the query takes the request.
            reply(OK, "orders matching ${request.head.target.query.get_or("")}")
        Found(OrderCreate):
            -- So does one that needs the content.
            reply(OK, "read ${request.body.length()} bytes")
        Found(OrderLine(order, line)):
            reply(OK, "order ${order} line ${line}")
        Found(Static(segments)):
            static_file(segments)
        Answered(response):
            if response.status == NOT_FOUND:
                { response |
                    fields = response.fields.concat(content_type("text/html")),
                    body = "<p>No such page.".to_bytes()
                }
            else:
                response


private pure func file_under(base: Path, segments: List[String]) -> Result[Path, SegmentError]:
    match segments:
        []:
            base.join_segment("index.html")
        [""]:
            base.join_segment("index.html")
        [file]:
            base.join_segment(file)
        [first, ...rest]:
            match base.join_segment(first):
                Ok(below): file_under(below, rest)
                Err(error): Err(error)


private pure func static_file(segments: List[String]) -> Response:
    match to_path("public"):
        Ok(root):
            match file_under(root, segments):
                Ok(file): reply(OK, "would read ${file}")
                Err(error): reply(NOT_FOUND, "${error}")
        Err(error):
            reply(INTERNAL_SERVER_ERROR, "${error}")


-- `to_fields` gives `None` only for a name or value a header cannot hold, and
-- the literals passed here are ones it can.
private pure func content_type(media_type: String) -> List[Field]:
    to_fields([("content-type", media_type)]).get_or([])


private pure func reply(status: Status, text: String) -> Response:
    { status = status, fields = content_type("text/plain"), body = "${text}\n".to_bytes() }


private func main(args: List[String]) -> Int:
    allow Console, Network(network/tcp.listener), Clock:
        serve(args)


private func serve(args: List[String]) -> Int:
    match args:
        [_, port_text]:
            match port_text.parse_int():
                Some(port):
                    match serve_http_at(LOOPBACK_IPV4, port, 16, DEFAULT_SERVER_SETTINGS, answer):
                        Ok(_):
                            0
                        Err(error):
                            print_error("cannot listen: ${error}")
                            1
                None:
                    print_error("usage: server PORT")
                    2
        _:
            print_error("usage: server PORT")
            2
```

[`examples/orders.brp`](examples/orders.brp) is a second one.

## Writing `endpoint_at`

- Wrap each endpoint in `Some(...)` and end with `_: None`.
- A typed segment is an ordinary call: `id.parse_int()`. For two, match
  `(a.parse_int(), b.parse_int())`, as above. For one, `map` with a lambda,
  written `pure func(number: Int): on(GET, OrderShow(number))`.
- `parse_int` accepts a sign and leading zeros, so `/orders/+4/lines/002` is
  order 4, line 2, unless the program refuses it.
- Name a method once. `on(GET, A).and_on(GET, B)` answers `B`.

## Testing the routes

`endpoint_at` is pure and `network/http_test` builds validated `Request`s and
runs handlers through `network/http_server`'s connection loop in memory, with
no sockets and no permissions. Save the program above as `server.brp` and this beside it as `server.test.brp`,
then run `blorp test --target unit`:

```blorp
import:
    bytes: Bytes
    network/http: GET, HEAD, OK
    network/http_test:
        RecordedResponse,
        RequestBuilder,
        body_text,
        build,
        get_header,
        serve_request,
        test_request
    routing: Routed(Found), routed
    testing: TestFailure
    ./server: Route(OrderLine), answer, endpoint_at


pure test func routes_order_line() -> Result[Void, TestFailure]:
    request ?= test_request(GET, "/orders/4/lines/2").build()

    match request.routed(endpoint_at):
        Found(OrderLine(order, line)): assert (order == 4).and(line == 2)
        _: assert False, "not the order line route"

    Ok(void)


pure test "an order line reaches its route":
    assert routes_order_line()


test func serves_get_and_head_in_memory() -> Result[Void, TestFailure]:
    get_req ?= test_request(GET, "/orders/4/lines/2").build()
    res: RecordedResponse = serve_request(get_req, answer)
    assert res.status == OK
    assert res.get_header("content-type") == Some("text/plain")
    assert res.body_text() == Some("order 4 line 2\n")

    head_req ?= test_request(HEAD, "/orders/4/lines/2").build()
    head_res = serve_request(head_req, answer)
    assert head_res.status == OK
    assert head_res.body.is_empty()
    assert head_res.get_header("content-length") == Some("15")
    Ok(void)


test "answer handles GET and HEAD through http_server framing":
    assert serves_get_and_head_in_memory()
```

## What `routed` does

- The segments are the target's path split at `/` and percent-decoded once.
  The query is not among them. `/` is `[]`.
- A trailing slash is its own path: `/orders/` is `["orders", ""]`. So
  `["users", name]` matches `/users/` with an empty name, and
  `["static", ...rest]` matches `/static` with an empty rest.
- 404 when `endpoint_at` gives `None`, and, without asking it, for escapes that
  are not UTF-8, a segment that is `.` or `..` or holds a decoded `/` or NUL,
  or an empty segment before the last (`//`, `/a//b`). An identifier holding
  an encoded slash therefore cannot be routed.
- 405 for a method the endpoint does not name, one the server has never heard
  of included. `Allow` lists the methods in the order first named, `HEAD`
  after `GET` and `OPTIONS` last, unless the endpoint names them itself.
- `HEAD` takes the `GET` route and `OPTIONS` is 204 with `Allow`, unless the
  endpoint names them. `OPTIONS *` is 204.
- What the package answers (`Answered`) has no content. To give 404 its own
  page, check the status, as above: the same case carries 405 and the 204.

## What the program must still do

- **Access control.** 404, 405 and the answer to `OPTIONS` come before anything
  the program checks, so which paths exist is visible to anyone.
- **Files.** Join each segment with `path.join_segment`, which refuses what a
  path component must not hold, and decide what an empty last segment means
  (above, `index.html`). The package does not make a file handler safe: links
  under the directory are the handler's to think about. Hidden files
  (`/static/.env`, `/static/.git/config`) reach the handler, and are served
  unless it refuses a leading dot, as
  [`examples/orders.brp`](examples/orders.brp) does.
- **Logs.** A segment can hold control bytes; escape it before logging it.
