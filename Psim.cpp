/*
On my honor, I have neither given nor received unauthorized aid on this assignment.
*/

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

using std::string;
using std::vector;

// ============================================================
// Utility helpers
// ============================================================

static inline string trim(const string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) b++;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) e--;
    return s.substr(b, e - b);
}

static inline bool is_opcode_arith(const string& op) {
    return (op == "ADD" || op == "SUB" || op == "AND" || op == "OR");
}

static inline bool is_opcode_load(const string& op) {
    return (op == "LD");
}

static inline vector<string> parse_angle_token_fields(const string& line) {
    auto l = trim(line);
    if (l.empty()) return {};
    size_t p1 = l.find('<');
    size_t p2 = l.find('>');
    if (p1 == string::npos || p2 == string::npos || p2 <= p1 + 1) return {};

    string inside = l.substr(p1 + 1, p2 - (p1 + 1));
    vector<string> parts;
    std::stringstream ss(inside);
    string item;
    while (std::getline(ss, item, ',')) parts.push_back(trim(item));
    return parts;
}

// ============================================================
// Token types
// ============================================================

struct InstrTokenINM {
    int seq = -1;
    string op;
    string dst;
    string src1_reg;
    string src2_reg;

    string to_string() const {
        std::ostringstream out;
        out << "<" << op << "," << dst << "," << src1_reg << "," << src2_reg << ">";
        return out.str();
    }
};

struct InstrTokenWithVals { // for INB/AIB/LIB
    int seq = -1;
    string op;
    string dst;
    int src1_val = 0;
    int src2_val = 0;

    string to_string() const {
        std::ostringstream out;
        out << "<" << op << "," << dst << "," << src1_val << "," << src2_val << ">";
        return out.str();
    }
};

struct AddrTokenADB {
    int seq = -1;
    string dst;
    int addr = 0;

    string to_string() const {
        std::ostringstream out;
        out << "<" << dst << "," << addr << ">";
        return out.str();
    }
};

struct ResultTokenREB {
    int seq = -1;
    string dst;
    int value = 0;

    string to_string() const {
        std::ostringstream out;
        out << "<" << dst << "," << value << ">";
        return out.str();
    }
};

struct RegTokenRGF {
    string reg; // R0..R7
    int value = 0;

    string to_string() const {
        std::ostringstream out;
        out << "<" << reg << "," << value << ">";
        return out.str();
    }
};

struct MemTokenDAM {
    int addr = 0; // 0..7
    int value = 0;

    string to_string() const {
        std::ostringstream out;
        out << "<" << addr << "," << value << ">";
        return out.str();
    }
};

// ============================================================
// Places
// ============================================================

struct Places {
    vector<InstrTokenINM>      INM;
    vector<InstrTokenWithVals> INB;
    vector<InstrTokenWithVals> AIB;
    vector<InstrTokenWithVals> LIB;
    vector<AddrTokenADB>       ADB;
    vector<ResultTokenREB>     REB;

    std::map<string,int> RGF; // reg -> value
    std::map<int,int>    DAM; // addr -> value
};

// ============================================================
// Output formatting
// ============================================================

static inline string join_tokens(const vector<string>& items) {
    std::ostringstream out;
    for (size_t i = 0; i < items.size(); i++) {
        if (i) out << ",";
        out << items[i];
    }
    return out.str();
}

static void write_snapshot(std::ofstream& ofs, int step, const Places& p) {
    ofs << "STEP " << step << ":\n";

    {
        vector<string> items;
        items.reserve(p.INM.size());
        for (const auto& t : p.INM) items.push_back(t.to_string());
        ofs << "INM:" << join_tokens(items) << "\n";
    }
    {
        vector<string> items;
        items.reserve(p.INB.size());
        for (const auto& t : p.INB) items.push_back(t.to_string());
        ofs << "INB:" << join_tokens(items) << "\n";
    }
    {
        vector<string> items;
        items.reserve(p.AIB.size());
        for (const auto& t : p.AIB) items.push_back(t.to_string());
        ofs << "AIB:" << join_tokens(items) << "\n";
    }
    {
        vector<string> items;
        items.reserve(p.LIB.size());
        for (const auto& t : p.LIB) items.push_back(t.to_string());
        ofs << "LIB:" << join_tokens(items) << "\n";
    }
    {
        vector<string> items;
        items.reserve(p.ADB.size());
        for (const auto& t : p.ADB) items.push_back(t.to_string());
        ofs << "ADB:" << join_tokens(items) << "\n";
    }
    {
        vector<string> items;
        items.reserve(p.REB.size());
        for (const auto& t : p.REB) items.push_back(t.to_string());
        ofs << "REB:" << join_tokens(items) << "\n";
    }
    {
        // RGF sorted by reg name (R0..R7) – map order is lexicographic; for R0..R7 this is fine.
        vector<string> items;
        for (const auto& [reg,val] : p.RGF) {
            RegTokenRGF rt{reg,val};
            items.push_back(rt.to_string());
        }
        ofs << "RGF:" << join_tokens(items) << "\n";
    }
    {
        // DAM sorted by address
        vector<string> items;
        for (const auto& [addr,val] : p.DAM) {
            MemTokenDAM mt{addr,val};
            items.push_back(mt.to_string());
        }
        ofs << "DAM:" << join_tokens(items) << "\n\n";
    }
}

// ============================================================
// Simulator
// ============================================================

struct FirePlan {
    bool READ_DECODE = false;

    std::optional<int> issue1_idx_inb;
    std::optional<int> issue2_idx_inb;

    bool ALU  = false;
    bool ADDR = false;
    bool LOAD = false;
    bool WRITE = false;

    std::optional<int> inm_top_idx;
    std::optional<int> aib_take_idx;
    std::optional<int> lib_take_idx;
    std::optional<int> adb_take_idx;
    std::optional<int> reb_take_idx; //
};

static std::optional<int> find_first_idx_matching(const vector<InstrTokenWithVals>& v, bool want_load) {
    for (int i = 0; i < (int)v.size(); i++) {
        if (want_load && is_opcode_load(v[i].op)) return i;
        if (!want_load && is_opcode_arith(v[i].op)) return i;
    }
    return std::nullopt;
}

static std::optional<int> find_min_seq_idx_reb(const vector<ResultTokenREB>& reb) {
    if (reb.empty()) return std::nullopt;
    int best_i = 0;
    int best_seq = reb[0].seq;
    for (int i = 1; i < (int)reb.size(); i++) {
        if (reb[i].seq < best_seq) {
            best_seq = reb[i].seq;
            best_i = i;
        }
    }
    return best_i;
}

static FirePlan compute_fire_plan(const Places& start) {
    FirePlan fp;

    // READ and DECODE. enabled if INM has a top instruction AND its src regs exist in RGF.
    if (!start.INM.empty()) {
        fp.inm_top_idx = 0; // always “top (in-order)”; INM maintained in-order
        const auto& it = start.INM[0];
        bool has1 = (start.RGF.find(it.src1_reg) != start.RGF.end());
        bool has2 = (start.RGF.find(it.src2_reg) != start.RGF.end());
        if (has1 && has2) fp.READ_DECODE = true;
    }

    // ISSUE1/ISSUE2 enabled based on tokens present in INB at cycle start
    fp.issue1_idx_inb = find_first_idx_matching(start.INB, false);
    fp.issue2_idx_inb = find_first_idx_matching(start.INB, true);

    // ALU/ADDR/LOAD: enabled if corresponding buffers non-empty at start
    if (!start.AIB.empty()) { fp.ALU = true;  fp.aib_take_idx = 0; }
    if (!start.LIB.empty()) { fp.ADDR = true; fp.lib_take_idx = 0; }
    if (!start.ADB.empty()) { fp.LOAD = true; fp.adb_take_idx = 0; }

    // WRITE. enabled if REB has at least one token at start
    fp.reb_take_idx = find_min_seq_idx_reb(start.REB);
    if (fp.reb_take_idx.has_value()) fp.WRITE = true;

    return fp;
}

static int alu_compute(const string& op, int a, int b) {
    if (op == "ADD") return a + b;
    if (op == "SUB") return a - b;
    if (op == "AND") return a & b;
    if (op == "OR")  return a | b;
    return 0;
}

// Remove element by index (vector order preserved for remaining)
template <typename T>
static T take_by_index(vector<T>& v, int idx) {
    T out = v[idx];
    v.erase(v.begin() + idx);
    return out;
}

static bool step_once(const Places& start, Places& end) {
    FirePlan fp = compute_fire_plan(start);

    bool any_fired = false;

    if (fp.READ_DECODE && fp.inm_top_idx.has_value()) {
        const auto& top = start.INM[*fp.inm_top_idx];
        int v1 = start.RGF.at(top.src1_reg);
        int v2 = start.RGF.at(top.src2_reg);

        (void)take_by_index(end.INM, *fp.inm_top_idx);

        // produce decoded token into INB (in end)
        InstrTokenWithVals inb;
        inb.seq = top.seq;
        inb.op = top.op;
        inb.dst = top.dst;
        inb.src1_val = v1;
        inb.src2_val = v2;
        end.INB.push_back(inb);

        any_fired = true;
    }

    if (fp.issue1_idx_inb.has_value()) {
        int seq_to_move = start.INB[*fp.issue1_idx_inb].seq;

        auto it = std::find_if(end.INB.begin(), end.INB.end(),
                               [&](const InstrTokenWithVals& t){ return t.seq == seq_to_move; });
        if (it != end.INB.end()) {
            end.AIB.push_back(*it);
            end.INB.erase(it);
            any_fired = true;
        }
    }

    if (fp.issue2_idx_inb.has_value()) {
        int seq_to_move = start.INB[*fp.issue2_idx_inb].seq;

        auto it = std::find_if(end.INB.begin(), end.INB.end(),
                               [&](const InstrTokenWithVals& t){ return t.seq == seq_to_move; });
        if (it != end.INB.end()) {
            end.LIB.push_back(*it);
            end.INB.erase(it);
            any_fired = true;
        }
    }

    if (fp.ALU && fp.aib_take_idx.has_value()) {
        int seq_to_take = start.AIB[0].seq;
        auto it = std::find_if(end.AIB.begin(), end.AIB.end(),
                               [&](const InstrTokenWithVals& t){ return t.seq == seq_to_take; });
        if (it != end.AIB.end()) {
            InstrTokenWithVals inst = *it;
            end.AIB.erase(it);

            ResultTokenREB r;
            r.seq = inst.seq;
            r.dst = inst.dst;
            r.value = alu_compute(inst.op, inst.src1_val, inst.src2_val);
            end.REB.push_back(r);

            any_fired = true;
        }
    }

    if (fp.ADDR && fp.lib_take_idx.has_value()) {
        int seq_to_take = start.LIB[0].seq;
        auto it = std::find_if(end.LIB.begin(), end.LIB.end(),
                               [&](const InstrTokenWithVals& t){ return t.seq == seq_to_take; });
        if (it != end.LIB.end()) {
            InstrTokenWithVals inst = *it;
            end.LIB.erase(it);

            AddrTokenADB a;
            a.seq = inst.seq;
            a.dst = inst.dst;
            a.addr = inst.src1_val + inst.src2_val;
            end.ADB.push_back(a);

            any_fired = true;
        }
    }

    // 6) LOAD: consume one from ADB, read DAM, produce into REB
    if (fp.LOAD && fp.adb_take_idx.has_value()) {
        int seq_to_take = start.ADB[0].seq;
        auto it = std::find_if(end.ADB.begin(), end.ADB.end(),
                               [&](const AddrTokenADB& t){ return t.seq == seq_to_take; });
        if (it != end.ADB.end()) {
            AddrTokenADB addrTok = *it;
            end.ADB.erase(it);

            int loaded = start.DAM.at(addrTok.addr);

            ResultTokenREB r;
            r.seq = addrTok.seq;
            r.dst = addrTok.dst;
            r.value = loaded;
            end.REB.push_back(r);

            any_fired = true;
        }
    }

    if (fp.WRITE && fp.reb_take_idx.has_value()) {
        int seq_to_write = start.REB[*fp.reb_take_idx].seq;

        auto it = std::find_if(end.REB.begin(), end.REB.end(),
                               [&](const ResultTokenREB& t){ return t.seq == seq_to_write; });
        if (it != end.REB.end()) {
            ResultTokenREB r = *it;
            end.REB.erase(it);

            // update register file
            end.RGF[r.dst] = r.value;

            any_fired = true;
        }
    }

    return any_fired;
}

// ============================================================
// Input loading
// ============================================================

static Places load_initial_places() {
    Places p;

    // Registers
    {
        std::ifstream f("registers.txt");
        string line;
        while (std::getline(f, line)) {
            line = trim(line);
            if (line.empty()) continue;
            auto fields = parse_angle_token_fields(line);
            if (fields.size() != 2) continue;
            string reg = fields[0];
            int val = std::stoi(fields[1]);
            p.RGF[reg] = val;
        }
    }

    // Data memory
    {
        std::ifstream f("datamemory.txt");
        string line;
        while (std::getline(f, line)) {
            line = trim(line);
            if (line.empty()) continue;
            auto fields = parse_angle_token_fields(line);
            if (fields.size() != 2) continue;
            int addr = std::stoi(fields[0]);
            int val  = std::stoi(fields[1]);
            p.DAM[addr] = val;
        }
    }

    // Instructions (INM)
    {
        std::ifstream f("instructions.txt");
        string line;
        int seq = 0;
        while (std::getline(f, line)) {
            line = trim(line);
            if (line.empty()) continue;
            auto fields = parse_angle_token_fields(line);
            if (fields.size() != 4) continue;

            InstrTokenINM it;
            it.seq = seq++;
            it.op  = fields[0];
            it.dst = fields[1];
            it.src1_reg = fields[2];
            it.src2_reg = fields[3];
            p.INM.push_back(it);
        }
    }

    return p;
}

// ============================================================
// Main
// ============================================================

int main() {
    Places cur = load_initial_places();

    std::ofstream sim("simulation.txt");
    if (!sim) {
        std::cerr << "Error: could not open simulation.txt for writing\n";
        return 1;
    }

    // STEP 0 = initial state
    write_snapshot(sim, 0, cur);

    int step = 0;
    while (true) {
        Places next = cur;                 // copy current -> next
        bool fired = step_once(cur, next); // transitions enabled at cur, effects to next

        if (!fired){
            break;
        }

        step++;
        cur = std::move(next);
        write_snapshot(sim, step, cur);
    }

    return 0;
}
