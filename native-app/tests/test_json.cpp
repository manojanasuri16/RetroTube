#include "../core/json.h"
#include "check.h"
#include <string.h>
using namespace yt;

static bool P(const char* s, Json& j) { return Json::parse(s, strlen(s), j); }

int main() {
    Json j;
    CHECK(P("{\"a\":[1,-2,3.5,true,false,null],\"b\":{\"c\":\"x\\u00e9\\\"\\\\\\n/\"},\"e\":[],\"f\":{}}", j));
    CHECK(j.isObj() && j.size() == 4);
    CHECK(j.path("a.0").toInt() == 1 && j.path("a.1").toInt() == -2 && j.path("a.2").num() == 3.5);
    CHECK(j.path("a.3").b() && !j.path("a.4").b() && j.path("a.5").isNull());
    CHECK_EQ(j.path("b.c").str(), "x\xC3\xA9\"\\\n/");
    CHECK(j.get("e").isArr() && j.get("e").size() == 0 && j.get("f").isObj());
    CHECK(j.path("a.9").isNull() && j.path("zz.y").isNull() && j.get("zz").isNull());
    CHECK_EQ(j.key(1), "b");
    CHECK(j.path("a").size() == 6);

    CHECK(P("\"a\\u00e9\\/\\n\\t\\\"\\\\\"", j));
    CHECK_EQ(j.str(), "a\xC3\xA9/\n\t\"\\");
    CHECK(P("[1e3, -0.5, 10]", j));
    CHECK(j.at(0).num() == 1000.0 && j.at(1).num() == -0.5 && j.at(2).toInt() == 10);
    CHECK(P("\"\\ud83d\\ude00\"", j));
    CHECK_EQ(j.str(), "\xF0\x9F\x98\x80");
    CHECK(P("\"\\ud83dx\"", j));
    CHECK_EQ(j.str(), "\xEF\xBF\xBD" "x");
    CHECK(P("{\"t\": \"caf\xC3\xA9\"}", j));
    CHECK_EQ(j.get("t").str(), "caf\xC3\xA9");
    CHECK(P("\xEF\xBB\xBF[]", j));          // BOM
    CHECK(P(" {\"k\":1,\"k\":2} ", j) && j.get("k").toInt() == 2);   // last duplicate wins

    const char* bad[] = { "{", "[1,", "\"x", "{\"a\" 1}x", "nul", "", "[1 2]", "{\"a\":}", "01x", "\"\\q\"", 0 };
    for (int i = 0; bad[i]; i++) { Json b; CHECK(!P(bad[i], b)); CHECK(b.isNull()); }

    // depth limit
    Str deep(200, '['), ok(100, '[');
    deep += Str(200, ']'); ok += Str(100, ']');
    CHECK(!Json::parse(deep, j));
    CHECK(Json::parse(ok, j));

    // copy is deep
    Json c;
    CHECK(P("{\"a\":[{\"b\":1}]}", j));
    c = j;
    j = Json();
    CHECK(c.path("a.0.b").toInt() == 1 && j.isNull());
    Json c2(c);
    CHECK(c2.path("a.0.b").toInt() == 1);

    CHECK_EQ(JsonQuote("a\"b\\c\n\x01\xC3\xA9"), "\"a\\\"b\\\\c\\n\\u0001\xC3\xA9\"");
    CHECK(P("{\"x\":0,\"y\":\"\"}", j) && !j.get("x").truthy() && !j.get("y").truthy() && !j.get("n").truthy());
    TEST_DONE("test_json");
}
