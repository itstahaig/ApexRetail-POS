// ============================================================
//  ApexRetail Management System — Backend Server
//  C++17 | Raw POSIX Sockets | SQLite3
//  Compile:
//    g++ -std=c++17 -O2 -o apexretail main.cpp -lsqlite3
//  Run:
//    ./apexretail
// ============================================================

#include <iostream>
#include <string>
#include <sstream>
#include <cstdio>
#include <cstring>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <sqlite3.h>

using namespace std;

// ─────────────────────────────────────────────
//  Helpers
// ─────────────────────────────────────────────

// Escape a raw string for safe embedding inside a JSON value.
static string json_escape(const string& s) {
    string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    return out;
}

// Format a double cleanly (no trailing zeros like "25.000000").
static string fmt_double(double v) {
    char buf[64];
    // Use up to 2 decimal places; strip unnecessary trailing zeros.
    snprintf(buf, sizeof(buf), "%.2f", v);
    return string(buf);
}

// ─────────────────────────────────────────────
//  HTTP response builders
// ─────────────────────────────────────────────

// Standard headers shared by every response.
static string http_headers(int status,
                            const string& content_type,
                            size_t content_length) {
    string status_text = (status == 200) ? "OK"
                       : (status == 400) ? "Bad Request"
                       : (status == 404) ? "Not Found"
                                         : "Internal Server Error";
    return "HTTP/1.1 " + to_string(status) + " " + status_text + "\r\n"
           "Content-Type: "   + content_type + "\r\n"
           "Content-Length: " + to_string(content_length) + "\r\n"
           "Access-Control-Allow-Origin: *\r\n"
           "Connection: close\r\n"
           "\r\n";
}

static string make_response(int status,
                             const string& content_type,
                             const string& body) {
    return http_headers(status, content_type, body.size()) + body;
}

// ─────────────────────────────────────────────
//  Database helpers
// ─────────────────────────────────────────────

static sqlite3* open_db() {
    sqlite3* db = nullptr;
    if (sqlite3_open("apexretail.db", &db) != SQLITE_OK) {
        cerr << "❌ Cannot open database: " << sqlite3_errmsg(db) << endl;
        sqlite3_close(db);
        return nullptr;
    }
    return db;
}

static void execute_sql(const string& sql) {
    sqlite3* db = open_db();
    if (!db) return;
    char* err = nullptr;
    sqlite3_exec(db, sql.c_str(), nullptr, nullptr, &err);
    if (err) {
        cerr << "⚠️  SQL error: " << err << endl;
        sqlite3_free(err);
    }
    sqlite3_close(db);
}

static void init_database() {
    execute_sql(
        "CREATE TABLE IF NOT EXISTS inventory ("
        "  product_id     INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  product_name   TEXT    NOT NULL,"
        "  sku            TEXT    UNIQUE NOT NULL,"
        "  category       TEXT,"
        "  stock_quantity INTEGER NOT NULL,"
        "  unit_price     REAL    NOT NULL"
        ");"
    );
    // Seed data — INSERT OR IGNORE is idempotent.
    execute_sql("INSERT OR IGNORE INTO inventory "
                "(product_id, product_name, sku, category, stock_quantity, unit_price) "
                "VALUES (1, 'Wireless Mouse', 'MS-01', 'Electronics', 50, 25.00);");
    execute_sql("INSERT OR IGNORE INTO inventory "
                "(product_id, product_name, sku, category, stock_quantity, unit_price) "
                "VALUES (2, 'Mechanical Keyboard', 'KB-02', 'Electronics', 30, 75.00);");
    execute_sql("INSERT OR IGNORE INTO inventory "
                "(product_id, product_name, sku, category, stock_quantity, unit_price) "
                "VALUES (3, 'USB-C Hub 7-Port', 'HB-03', 'Accessories', 120, 39.99);");
    execute_sql("INSERT OR IGNORE INTO inventory "
                "(product_id, product_name, sku, category, stock_quantity, unit_price) "
                "VALUES (4, '27\" 4K Monitor', 'MN-04', 'Electronics', 15, 349.00);");
    cout << "✅ Database initialised." << endl;
}

// ─────────────────────────────────────────────
//  Route handlers
// ─────────────────────────────────────────────

// GET /  →  serve the HTML frontend.
static string handle_get_root() {
    FILE* f = fopen("templates/index.html", "r");
    if (!f) {
        string body = "<h1>404 — templates/index.html not found</h1>"
                      "<p>Make sure the <code>templates/</code> folder "
                      "sits next to the binary.</p>";
        return make_response(404, "text/html; charset=utf-8", body);
    }
    string content;
    char buf[4096];
    while (fgets(buf, sizeof(buf), f)) content += buf;
    fclose(f);
    return make_response(200, "text/html; charset=utf-8", content);
}

// GET /api/inventory  →  JSON array of all rows.
static string handle_get_inventory() {
    sqlite3* db = open_db();
    if (!db) {
        return make_response(500, "application/json",
                             "{\"error\":\"Database unavailable\"}");
    }

    const char* query = "SELECT product_id, product_name, sku, category, "
                        "stock_quantity, unit_price FROM inventory ORDER BY product_id;";
    sqlite3_stmt* stmt = nullptr;
    string json = "[";

    if (sqlite3_prepare_v2(db, query, -1, &stmt, nullptr) == SQLITE_OK) {
        bool first = true;
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            if (!first) json += ",";
            first = false;

            int    id    = sqlite3_column_int(stmt, 0);
            string name  = sqlite3_column_text(stmt, 1)
                           ? (const char*)sqlite3_column_text(stmt, 1) : "";
            string sku   = sqlite3_column_text(stmt, 2)
                           ? (const char*)sqlite3_column_text(stmt, 2) : "";
            string cat   = sqlite3_column_text(stmt, 3)
                           ? (const char*)sqlite3_column_text(stmt, 3) : "";
            int    qty   = sqlite3_column_int(stmt, 4);
            double price = sqlite3_column_double(stmt, 5);

            json += "{";
            json += "\"product_id\":"    + to_string(id)         + ",";
            json += "\"product_name\":\"" + json_escape(name)    + "\",";
            json += "\"sku\":\""          + json_escape(sku)     + "\",";
            json += "\"category\":\""     + json_escape(cat)     + "\",";
            json += "\"stock_quantity\":" + to_string(qty)        + ",";
            json += "\"unit_price\":"     + fmt_double(price);
            json += "}";
        }
    }
    sqlite3_finalize(stmt);
    sqlite3_close(db);
    json += "]";

    return make_response(200, "application/json", json);
}

// ─────────────────────────────────────────────
//  Minimal JSON key extractor
//  Handles both string values  "key":"val"
//  and numeric values          "key":42
// ─────────────────────────────────────────────
static string parse_json_value(const string& body, const string& key) {
    // Find  "key"  in the body.
    string needle = "\"" + key + "\"";
    size_t pos = body.find(needle);
    if (pos == string::npos) return "";

    // Skip past the key and any whitespace/colon.
    size_t colon = body.find(':', pos + needle.size());
    if (colon == string::npos) return "";
    size_t start = colon + 1;
    while (start < body.size() && body[start] == ' ') start++;

    if (start >= body.size()) return "";

    if (body[start] == '"') {
        // String value — scan until closing unescaped quote.
        start++;  // skip opening quote
        string value;
        for (size_t i = start; i < body.size(); i++) {
            if (body[i] == '\\' && i + 1 < body.size()) {
                value += body[++i];  // simple escape pass-through
            } else if (body[i] == '"') {
                break;
            } else {
                value += body[i];
            }
        }
        return value;
    } else {
        // Numeric / boolean / null — scan until delimiter.
        size_t end = start;
        while (end < body.size() &&
               body[end] != ',' && body[end] != '}' &&
               body[end] != ']' && body[end] != ' ') {
            end++;
        }
        return body.substr(start, end - start);
    }
}

// POST /api/inventory/add  →  insert a new product row.
// FIX: Uses prepared statements (sqlite3_bind_*) — eliminates SQL injection.
static string handle_post_add(const string& body) {
    string name  = parse_json_value(body, "product_name");
    string sku   = parse_json_value(body, "sku");
    string cat   = parse_json_value(body, "category");
    string qty_s = parse_json_value(body, "stock_quantity");
    string prc_s = parse_json_value(body, "unit_price");

    // Basic validation.
    if (name.empty() || sku.empty() || qty_s.empty() || prc_s.empty()) {
        return make_response(400, "application/json",
                             "{\"success\":false,\"message\":\"Missing required fields\"}");
    }

    int    qty   = 0;
    double price = 0.0;
    try {
        qty   = stoi(qty_s);
        price = stod(prc_s);
    } catch (...) {
        return make_response(400, "application/json",
                             "{\"success\":false,\"message\":\"Invalid qty or price\"}");
    }

    if (qty < 0 || price < 0) {
        return make_response(400, "application/json",
                             "{\"success\":false,\"message\":\"qty and price must be >= 0\"}");
    }

    sqlite3* db = open_db();
    if (!db) {
        return make_response(500, "application/json",
                             "{\"success\":false,\"message\":\"Database unavailable\"}");
    }

    const char* sql = "INSERT INTO inventory "
                      "(product_name, sku, category, stock_quantity, unit_price) "
                      "VALUES (?, ?, ?, ?, ?);";
    sqlite3_stmt* stmt = nullptr;
    bool ok = false;
    string errmsg;

    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, name.c_str(),  -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, sku.c_str(),   -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, cat.c_str(),   -1, SQLITE_TRANSIENT);
        sqlite3_bind_int (stmt, 4, qty);
        sqlite3_bind_double(stmt, 5, price);

        int rc = sqlite3_step(stmt);
        if (rc == SQLITE_DONE) {
            ok = true;
        } else if (rc == SQLITE_CONSTRAINT) {
            errmsg = "SKU already exists";
        } else {
            errmsg = sqlite3_errmsg(db);
        }
    } else {
        errmsg = sqlite3_errmsg(db);
    }

    sqlite3_finalize(stmt);
    sqlite3_close(db);

    if (ok) {
        return make_response(200, "application/json", "{\"success\":true}");
    }
    return make_response(400, "application/json",
                         "{\"success\":false,\"message\":\"" + json_escape(errmsg) + "\"}");
}

// POST /api/mobile/checkout  →  deduct stock, return total.
// FIX: Uses prepared statements for the SELECT; inline to_string for UPDATE
//      (product_id is an integer we control — no injection risk there).
static string handle_post_checkout(const string& body) {
    string id_s  = parse_json_value(body, "product_id");
    string qty_s = parse_json_value(body, "quantity");

    if (id_s.empty() || qty_s.empty()) {
        return make_response(400, "application/json",
                             "{\"success\":false,\"message\":\"Missing product_id or quantity\"}");
    }

    int prod_id = 0, qty = 0;
    try {
        prod_id = stoi(id_s);
        qty     = stoi(qty_s);
    } catch (...) {
        return make_response(400, "application/json",
                             "{\"success\":false,\"message\":\"Invalid product_id or quantity\"}");
    }

    if (qty <= 0) {
        return make_response(400, "application/json",
                             "{\"success\":false,\"message\":\"Quantity must be > 0\"}");
    }

    sqlite3* db = open_db();
    if (!db) {
        return make_response(500, "application/json",
                             "{\"success\":false,\"message\":\"Database unavailable\"}");
    }

    // Begin transaction for atomicity.
    sqlite3_exec(db, "BEGIN;", nullptr, nullptr, nullptr);

    const char* sel_sql = "SELECT stock_quantity, unit_price FROM inventory "
                          "WHERE product_id = ?;";
    sqlite3_stmt* stmt = nullptr;
    string res_body;

    if (sqlite3_prepare_v2(db, sel_sql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, prod_id);

        if (sqlite3_step(stmt) == SQLITE_ROW) {
            int    stock = sqlite3_column_int(stmt, 0);
            double price = sqlite3_column_double(stmt, 1);

            if (stock >= qty) {
                double total = price * qty;

                // Update uses only the integer prod_id we parsed ourselves.
                const char* upd_sql =
                    "UPDATE inventory SET stock_quantity = stock_quantity - ? "
                    "WHERE product_id = ?;";
                sqlite3_stmt* upd_stmt = nullptr;
                if (sqlite3_prepare_v2(db, upd_sql, -1, &upd_stmt, nullptr) == SQLITE_OK) {
                    sqlite3_bind_int(upd_stmt, 1, qty);
                    sqlite3_bind_int(upd_stmt, 2, prod_id);
                    sqlite3_step(upd_stmt);
                }
                sqlite3_finalize(upd_stmt);

                sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr);
                res_body = "{\"success\":true,\"total\":" + fmt_double(total) + "}";
            } else {
                sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
                res_body = "{\"success\":false,\"message\":\"Insufficient stock\"}";
            }
        } else {
            sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
            res_body = "{\"success\":false,\"message\":\"Product not found\"}";
        }
    } else {
        sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
        res_body = "{\"success\":false,\"message\":\"Database query error\"}";
    }

    sqlite3_finalize(stmt);
    sqlite3_close(db);

    return make_response(200, "application/json", res_body);
}

// ─────────────────────────────────────────────
//  Main — socket loop
// ─────────────────────────────────────────────

int main() {
    init_database();

    int server_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) {
        cerr << "❌ Failed to create socket." << endl;
        return 1;
    }

    int opt = 1;
    ::setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in address{};
    address.sin_family      = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port        = htons(18080);

    if (::bind(server_fd, (struct sockaddr*)&address, sizeof(address)) < 0) {
        cerr << "❌ Bind failed on port 18080." << endl;
        return 1;
    }
    ::listen(server_fd, 16);
    cout << "🚀 ApexRetail running at http://127.0.0.1:18080/" << endl;

    while (true) {
        int client_fd = ::accept(server_fd, nullptr, nullptr);
        if (client_fd < 0) continue;

        // Read the request.  Use MSG_DONTWAIT after the first blocking recv
        // so we don't hang waiting for keep-alive bytes on macOS.
        char buffer[16384] = {0};
        int bytes = (int)::recv(client_fd, buffer, sizeof(buffer) - 1, 0);
        if (bytes <= 0) {
            ::close(client_fd);
            continue;
        }
        string request(buffer, bytes);

        // Log first line.
        size_t eol = request.find("\r\n");
        if (eol != string::npos)
            cout << "→ " << request.substr(0, eol) << endl;

        // Extract body (everything after the blank line).
        string body;
        size_t body_pos = request.find("\r\n\r\n");
        if (body_pos != string::npos)
            body = request.substr(body_pos + 4);

        // Route.
        string response;

        // OPTIONS pre-flight (browsers send this before POST with JSON).
        if (request.rfind("OPTIONS ", 0) == 0) {
            response = "HTTP/1.1 204 No Content\r\n"
                       "Access-Control-Allow-Origin: *\r\n"
                       "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
                       "Access-Control-Allow-Headers: Content-Type\r\n"
                       "Content-Length: 0\r\n"
                       "Connection: close\r\n\r\n";
        }
        else if (request.rfind("GET / ", 0) == 0 ||
                 request.rfind("GET / HTTP", 0) == 0 ||
                 request.rfind("GET /\r", 0) == 0) {
            response = handle_get_root();
        }
        else if (request.find("GET /api/inventory") != string::npos) {
            response = handle_get_inventory();
        }
        else if (request.find("POST /api/inventory/add") != string::npos) {
            response = handle_post_add(body);
        }
        else if (request.find("POST /api/mobile/checkout") != string::npos) {
            response = handle_post_checkout(body);
        }
        else {
            response = make_response(404, "application/json",
                                     "{\"error\":\"Route not found\"}");
        }

        ::send(client_fd, response.c_str(), response.size(), 0);
        ::close(client_fd);
    }

    ::close(server_fd);
    return 0;
}
