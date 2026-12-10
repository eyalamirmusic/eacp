#include "Common.h"

using namespace nano;
using eacp::HTTP::Request;
using eacp::HTTP::Response;

auto tDefaultRequest = test("HttpRequest/defaultsToEmptyGet") = []
{
    auto req = Request();
    check(req.url.empty());
    check(req.type == "GET");
    check(req.body.empty());
    check(req.headers.empty());
    check(req.formFields.empty());
    check(req.fileFields.empty());
};

auto tConstructorSetsUrl = test("HttpRequest/constructorSetsUrl") = []
{
    auto req = Request("https://example.com/path");
    check(req.url == "https://example.com/path");
    check(req.type == "GET");
};

auto tPostFactorySetsType = test("HttpRequest/postFactorySetsTypeAndBody") = []
{
    auto req = Request::post("https://example.com/api", "{\"x\":1}");
    check(req.url == "https://example.com/api");
    check(req.type == "POST");
    check(req.body == "{\"x\":1}");
};

auto tPostFactoryEmptyBody = test("HttpRequest/postFactoryAllowsEmptyBody") = []
{
    auto req = Request::post("https://example.com/api");
    check(req.type == "POST");
    check(req.body.empty());
};

auto tAddFormFieldAppends = test("HttpRequest/addFormFieldAppendsField") = []
{
    auto req = Request("https://example.com");
    req.addFormField("name", "alice");
    check(req.formFields.size() == 1);
    check(req.formFields[0].name == "name");
    check(req.formFields[0].value == "alice");
};

auto tAddFormFieldSwitchesToPost =
    test("HttpRequest/addFormFieldSwitchesToPost") = []
{
    auto req = Request("https://example.com");
    check(req.type == "GET");
    req.addFormField("a", "1");
    check(req.type == "POST");
};

auto tAddFormFieldChains = test("HttpRequest/addFormFieldReturnsSelf") = []
{
    auto req = Request("https://example.com");
    auto& ret = req.addFormField("a", "1").addFormField("b", "2");
    check(&ret == &req);
    check(req.formFields.size() == 2);
    check(req.formFields[1].name == "b");
    check(req.formFields[1].value == "2");
};

auto tAddFileFieldAppends = test("HttpRequest/addFileFieldAppendsField") = []
{
    auto req = Request("https://example.com");
    req.addFileField("upload", "/tmp/data.json", "application/json");
    check(req.fileFields.size() == 1);
    check(req.fileFields[0].fieldName == "upload");
    check(req.fileFields[0].filePath == "/tmp/data.json");
    check(req.fileFields[0].contentType == "application/json");
};

auto tAddFileFieldDefaultContentType =
    test("HttpRequest/addFileFieldDefaultsToOctetStream") = []
{
    auto req = Request("https://example.com");
    req.addFileField("upload", "/tmp/data.bin");
    check(req.fileFields[0].contentType == "application/octet-stream");
};

auto tAddFileFieldExtractsName =
    test("HttpRequest/addFileFieldExtractsFileName") = []
{
    auto req = Request("https://example.com");
    req.addFileField("a", "/tmp/sub/dir/report.pdf");
    check(req.fileFields[0].fileName == "report.pdf");
};

auto tAddFileFieldNoSeparator = test("HttpRequest/addFileFieldKeepsBareName") = []
{
    auto req = Request("https://example.com");
    req.addFileField("a", "report.pdf");
    check(req.fileFields[0].fileName == "report.pdf");
};

auto tAddFileFieldWindowsSeparator =
    test("HttpRequest/addFileFieldHandlesBackslashes") = []
{
    auto req = Request("https://example.com");
    req.addFileField("a", "C:\\Users\\me\\report.pdf");
    check(req.fileFields[0].fileName == "report.pdf");
};

auto tAddFileFieldSwitchesToPost =
    test("HttpRequest/addFileFieldSwitchesToPost") = []
{
    auto req = Request("https://example.com");
    req.addFileField("upload", "/tmp/data.bin");
    check(req.type == "POST");
};

auto tAddFileFieldChains = test("HttpRequest/addFileFieldReturnsSelf") = []
{
    auto req = Request("https://example.com");
    auto& ret = req.addFileField("a", "/tmp/a.bin").addFileField("b", "/tmp/b.bin");
    check(&ret == &req);
    check(req.fileFields.size() == 2);
};

auto tAddFileBytesCarriesContent =
    test("HttpRequest/addFileBytesCarriesContentInMemory") = []
{
    auto req = Request("https://example.com");
    req.addFileBytes("files[0]", "chart.png", "rendered bytes", "image/png");

    check(req.fileFields.size() == 1);
    check(req.fileFields[0].fieldName == "files[0]");
    check(req.fileFields[0].fileName == "chart.png");
    check(req.fileFields[0].contentType == "image/png");
    check(req.fileFields[0].content == "rendered bytes");
    check(req.fileFields[0].inMemory);
    check(req.fileFields[0].filePath.empty());
    check(req.type == "POST");
};

auto tAddFileBytesDefaultContentType =
    test("HttpRequest/addFileBytesDefaultsToOctetStream") = []
{
    auto req = Request("https://example.com");
    req.addFileBytes("a", "blob.bin", std::string("\0\1\2", 3));
    check(req.fileFields[0].contentType == "application/octet-stream");
};

auto tAddFileBytesChains = test("HttpRequest/addFileBytesReturnsSelf") = []
{
    auto req = Request("https://example.com");
    auto& ret =
        req.addFileBytes("a", "a.bin", "one").addFileBytes("b", "b.bin", "two");
    check(&ret == &req);
    check(req.fileFields.size() == 2);
};

auto tFileFieldFromPathIsNotInMemory =
    test("HttpRequest/addFileFieldStaysOnDisk") = []
{
    auto req = Request("https://example.com");
    req.addFileField("upload", "/tmp/data.bin");
    check(!req.fileFields[0].inMemory);
    check(req.fileFields[0].content.empty());
};

auto tHeadersAreUserOwned = test("HttpRequest/headersAreCallerControlled") = []
{
    auto req = Request("https://example.com");
    req.headers["X-Custom"] = "value";
    req.headers["Accept"] = "application/json";
    check(req.headers.size() == 2);
    check(req.headers["X-Custom"] == "value");
};

auto tDefaultResponse = test("HttpResponse/defaultsAreZeroed") = []
{
    auto res = Response();
    check(res.statusCode == 0);
    check(res.content.empty());
    check(res.error.empty());
    check(res.headers.empty());
};

auto tDefaultParamsEmpty = test("HttpRequest/paramsDefaultEmpty") = []
{
    auto req = Request();
    check(req.params.empty());
    check(req.remoteAddr.empty());
    check(req.remotePort == -1);
};

auto tUrlEncodeLeavesUnreserved = test("HttpUrlEncode/leavesUnreservedIntact") = []
{
    check(eacp::HTTP::urlEncode("") == "");
    check(eacp::HTTP::urlEncode("abcXYZ019-_.~") == "abcXYZ019-_.~");
};

auto tUrlEncodeEscapesReserved = test("HttpUrlEncode/escapesReservedCharacters") = []
{
    check(eacp::HTTP::urlEncode("hello world") == "hello%20world");
    check(eacp::HTTP::urlEncode("a+b") == "a%2Bb");
    check(eacp::HTTP::urlEncode("a/b?c=d&e") == "a%2Fb%3Fc%3Dd%26e");
    check(eacp::HTTP::urlEncode("100%") == "100%25");
};

// Uppercase hex, per RFC 3986 §2.1, and one escape per byte of UTF-8 rather
// than one per codepoint.
auto tUrlEncodeUsesUpperHex = test("HttpUrlEncode/usesUppercaseHexPerByte") = []
{
    check(eacp::HTTP::urlEncode("\xab") == "%AB");
    check(eacp::HTTP::urlEncode("caf\xC3\xA9") == "caf%C3%A9");
};

// A space becomes %20, not '+', so an encoded value is as valid in a route
// segment as it is in a query - the two places a bot spends its encoding.
auto tUrlEncodeRoundTrips = test("HttpUrlEncode/roundTripsThroughUrlDecode") = []
{
    auto raw = std::string("channels/12 34/messages?q=a+b&r=/x#frag");
    check(eacp::HTTP::urlEncode(raw).find('+') == std::string::npos);
    check(eacp::HTTP::urlDecode(eacp::HTTP::urlEncode(raw)) == raw);
};

auto tUrlDecodePlain = test("HttpUrlDecode/passesThroughPlainText") = []
{
    check(eacp::HTTP::urlDecode("hello") == "hello");
    check(eacp::HTTP::urlDecode("") == "");
};

auto tUrlDecodePercent = test("HttpUrlDecode/decodesPercentEscapes") = []
{
    check(eacp::HTTP::urlDecode("hello%20world") == "hello world");
    check(eacp::HTTP::urlDecode("a%2Bb") == "a+b");
    check(eacp::HTTP::urlDecode("%2F") == "/");
};

auto tUrlDecodeMixedCase = test("HttpUrlDecode/acceptsMixedHexCase") = []
{
    check(eacp::HTTP::urlDecode("%2f") == "/");
    check(eacp::HTTP::urlDecode("%2F") == "/");
    check(eacp::HTTP::urlDecode("%aB") == "\xab");
};

auto tUrlDecodePlus = test("HttpUrlDecode/decodesPlusAsSpace") = []
{ check(eacp::HTTP::urlDecode("hello+world") == "hello world"); };

auto tUrlDecodeBadEscape = test("HttpUrlDecode/leavesInvalidEscapeIntact") = []
{
    check(eacp::HTTP::urlDecode("100%") == "100%");
    check(eacp::HTTP::urlDecode("%ZZ") == "%ZZ");
};

auto tParseQueryEmpty = test("HttpParseQueryString/emptyYieldsEmpty") = []
{ check(eacp::HTTP::parseQueryString("").empty()); };

auto tParseQuerySingle = test("HttpParseQueryString/singlePair") = []
{
    auto p = eacp::HTTP::parseQueryString("foo=bar");
    check(p.size() == 1);
    check(p["foo"] == "bar");
};

auto tParseQueryMultiple = test("HttpParseQueryString/multiplePairs") = []
{
    auto p = eacp::HTTP::parseQueryString("a=1&b=2&c=3");
    check(p.size() == 3);
    check(p["a"] == "1");
    check(p["b"] == "2");
    check(p["c"] == "3");
};

auto tParseQueryDecoded = test("HttpParseQueryString/decodesValues") = []
{
    auto p = eacp::HTTP::parseQueryString("msg=hello%20world&path=%2Ftmp");
    check(p["msg"] == "hello world");
    check(p["path"] == "/tmp");
};

auto tParseQueryDecodedKeys = test("HttpParseQueryString/decodesKeys") = []
{
    auto p = eacp::HTTP::parseQueryString("a%20b=c");
    check(p["a b"] == "c");
};

auto tParseQueryFlagOnly = test("HttpParseQueryString/keyWithoutValueIsEmpty") = []
{
    auto p = eacp::HTTP::parseQueryString("flag&other=1");
    check(p.size() == 2);
    check(p["flag"] == "");
    check(p["other"] == "1");
};

auto tParseQueryEmptyValue = test("HttpParseQueryString/explicitEmptyValue") = []
{
    auto p = eacp::HTTP::parseQueryString("k=");
    check(p.size() == 1);
    check(p["k"] == "");
};

auto tParseQuerySkipsBlankSegments =
    test("HttpParseQueryString/ignoresBlankSegments") = []
{
    auto p = eacp::HTTP::parseQueryString("&a=1&&b=2&");
    check(p.size() == 2);
    check(p["a"] == "1");
    check(p["b"] == "2");
};

auto tHasHeaderExactMatch = test("HttpRequest/hasHeaderFindsExactKey") = []
{
    auto req = Request();
    req.headers["X-Token"] = "abc";
    check(req.hasHeader("X-Token"));
};

auto tHasHeaderCaseInsensitive = test("HttpRequest/hasHeaderIsCaseInsensitive") = []
{
    auto req = Request();
    req.headers["X-Token"] = "abc";
    check(req.hasHeader("x-token"));
    check(req.hasHeader("X-TOKEN"));
};

auto tHasHeaderMissing = test("HttpRequest/hasHeaderReturnsFalseForMissing") = []
{
    auto req = Request();
    req.headers["X-Token"] = "abc";
    check(!req.hasHeader("X-Other"));
};

auto tGetHeaderExactMatch = test("HttpRequest/getHeaderReturnsValue") = []
{
    auto req = Request();
    req.headers["X-Token"] = "abc";
    check(req.getHeader("X-Token") == "abc");
};

auto tGetHeaderCaseInsensitive = test("HttpRequest/getHeaderIsCaseInsensitive") = []
{
    auto req = Request();
    req.headers["Content-Type"] = "application/json";
    check(req.getHeader("content-type") == "application/json");
    check(req.getHeader("CONTENT-TYPE") == "application/json");
};

auto tGetHeaderMissing = test("HttpRequest/getHeaderReturnsEmptyForMissing") = []
{
    auto req = Request();
    check(req.getHeader("X-Missing").empty());
};

auto tHasParam = test("HttpRequest/hasParamFindsKey") = []
{
    auto req = Request();
    req.params["q"] = "hello";
    check(req.hasParam("q"));
    check(!req.hasParam("missing"));
};

auto tGetParam = test("HttpRequest/getParamReturnsValue") = []
{
    auto req = Request();
    req.params["q"] = "hello";
    check(req.getParam("q") == "hello");
    check(req.getParam("missing").empty());
};

auto tPathWithoutQueryNoQuery =
    test("HttpRequest/pathWithoutQueryReturnsUrlWhenNoQuery") = []
{
    auto req = Request();
    req.url = "/foo/bar";
    check(req.pathWithoutQuery() == "/foo/bar");
};

auto tPathWithoutQueryStripsQuery =
    test("HttpRequest/pathWithoutQueryStripsQueryString") = []
{
    auto req = Request();
    req.url = "/foo/bar?x=1&y=2";
    check(req.pathWithoutQuery() == "/foo/bar");
};

auto tPathWithoutQueryEmptyQuery =
    test("HttpRequest/pathWithoutQueryStripsEmptyQuery") = []
{
    auto req = Request();
    req.url = "/foo?";
    check(req.pathWithoutQuery() == "/foo");
};

auto tResponseSetContent = test("HttpResponse/setContentSetsBodyAndContentType") = []
{
    auto res = Response();
    res.setContent("hello", "text/plain");
    check(res.content == "hello");
    check(res.headers["Content-Type"] == "text/plain");
};

auto tResponseSetContentOverwrites =
    test("HttpResponse/setContentOverwritesContentType") = []
{
    auto res = Response();
    res.headers["Content-Type"] = "text/html";
    res.setContent("{}", "application/json");
    check(res.headers["Content-Type"] == "application/json");
};

auto tResponseSetHeader = test("HttpResponse/setHeaderStoresValue") = []
{
    auto res = Response();
    res.setHeader("X-Trace-Id", "abc");
    check(res.headers["X-Trace-Id"] == "abc");
};

auto tResponseSetHeaderOverwrites =
    test("HttpResponse/setHeaderOverwritesExistingKey") = []
{
    auto res = Response();
    res.setHeader("X-Trace-Id", "abc");
    res.setHeader("X-Trace-Id", "xyz");
    check(res.headers["X-Trace-Id"] == "xyz");
};

auto tResponseSetRedirectDefault = test("HttpResponse/setRedirectDefaultsTo302") = []
{
    auto res = Response();
    res.setRedirect("/login");
    check(res.statusCode == 302);
    check(res.headers["Location"] == "/login");
};

auto tResponseSetRedirectExplicitStatus =
    test("HttpResponse/setRedirectAcceptsExplicitStatus") = []
{
    auto res = Response();
    res.setRedirect("/new-home", 301);
    check(res.statusCode == 301);
    check(res.headers["Location"] == "/new-home");
};

auto tResponseSucceeded = test("HttpResponse/succeededMeansNoErrorAndA2xx") = []
{
    auto withStatus = [](int status, std::string error = {})
    {
        auto res = Response();
        res.statusCode = status;
        res.error = std::move(error);
        return res;
    };

    check(withStatus(200).succeeded());
    check(withStatus(204).succeeded());
    check(withStatus(299).succeeded());
    check(!withStatus(0).succeeded());
    check(!withStatus(199).succeeded());
    check(!withStatus(300).succeeded());
    check(!withStatus(404).succeeded());
    check(!withStatus(200, "connection reset").succeeded());
};
