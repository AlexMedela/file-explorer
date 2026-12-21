// Syntax colours for text previews: a small line tokenizer driven by a table of languages. It is not a parser:
// it knows comments, strings, numbers, keywords, built-in types and constants, calls, keys (JSON, YAML, TOML,
// INI), markup tags and attributes, decorators and preprocessor lines, shell variables and diff lines. What
// spans lines (block comments, triple-quoted and template strings, Lua long brackets, an open tag) is carried
// from line to line as a small state, worked out once per preview for the start of every line.

enum { SC_PLAIN, SC_KW, SC_STR, SC_NUM, SC_CMT, SC_FN, SC_TYPE, SC_CONST, SC_KEY, SC_TAG, SC_ATTR, SC_META, SC_ADD, SC_DEL, SC_N };
enum { SS_NORMAL, SS_BCMT, SS_TDQ, SS_TSQ, SS_BTICK, SS_LSTR, SS_LCMT, SS_MCMT, SS_TAG };
#define SS_KIND(s) ((s) & 15)
#define SS_LEVEL(s) ((s) >> 4)

#define SF_TRIPLE  (1u << 0)  // """ and ''' strings (Python, GDScript)
#define SF_BTICK   (1u << 1)  // `template` strings, across lines (JS, Go)
#define SF_HASHPRE (1u << 2)  // #include, #define ... (C family)
#define SF_DOLLAR  (1u << 3)  // $var, ${var} (shell, PHP, Makefile, GDScript node paths)
#define SF_JSON    (1u << 4)  // "key": in a string before a colon
#define SF_YAML    (1u << 5)  // key: at the start of a line
#define SF_INI     (1u << 6)  // [section] and key = value at the start of a line (TOML, INI)
#define SF_MARKUP  (1u << 7)  // <tags attr="x">, <!-- -->, &entities;
#define SF_CSS     (1u << 8)  // property: value, #hex, @rules
#define SF_CASEI   (1u << 9)  // keywords in any case (SQL)
#define SF_AT      (1u << 10) // @decorators, @annotations
#define SF_LUA     (1u << 11) // [[long strings]], --[[ comments ]]
#define SF_DIFF    (1u << 12) // whole lines: + added, - removed, @@ hunks
#define SF_CAPTYPE (1u << 13) // a Capitalised name is a type
#define SF_RUST    (1u << 14) // macro!() calls and 'lifetimes
#define SF_SHELL   (1u << 15) // # starts a comment only after a space; the first word is a command
#define SF_DASHID  (1u << 16) // names may hold dashes (CSS properties)
#define SF_NOSQ    (1u << 17) // ' is not a string quote

typedef struct {
    const char *exts;           // " py pyw "
    const char *names;          // whole file names, lower case: " makefile pkgbuild "
    const char *line1, *line2;  // line comment markers
    const char *bopen, *bclose; // block comment
    const char *kw, *types, *consts;
    u32 flags;
} SynLang;

#define C_KW " auto break case char const continue default do double else enum extern float for goto if inline int long register restrict return short signed sizeof static struct switch typedef union unsigned void volatile while _Bool _Atomic _Static_assert _Thread_local alignas alignof bool constexpr nullptr static_assert thread_local typeof "
#define CPP_KW " class namespace template typename public private protected virtual override final new delete this operator using friend explicit mutable try catch throw noexcept decltype concept requires co_await co_return co_yield import module export dynamic_cast static_cast reinterpret_cast const_cast "
#define C_TYPES " int8_t int16_t int32_t int64_t uint8_t uint16_t uint32_t uint64_t size_t ssize_t ptrdiff_t intptr_t uintptr_t off_t FILE va_list wchar_t char8_t char16_t char32_t string vector map set unordered_map unique_ptr shared_ptr u8 u16 u32 u64 i8 i16 i32 i64 f32 f64 vec2 vec3 vec4 ivec2 ivec3 ivec4 mat2 mat3 mat4 sampler2D samplerCube "
#define C_CONSTS " NULL true false nullptr EOF stdin stdout stderr "

// (in the order of SYN_LANGS)
enum { SL_PY, SL_GD, SL_JS, SL_LUA, SL_C, SL_RUST, SL_GO, SL_JAVA, SL_CS, SL_SWIFT, SL_ZIG, SL_PHP, SL_RUBY, SL_SH, SL_MAKE, SL_CMAKE, SL_DOCKER, SL_SQL, SL_JSON, SL_YAML, SL_INI, SL_HTML, SL_CSS, SL_DIFF, SL_COUNT };

static const SynLang SYN_LANGS[] = {
    // Python
    {" py pyw pyi pyx ", " sconstruct sconscript ", "#", NULL, NULL, NULL,
     " and as assert async await break class continue def del elif else except finally for from global if import in is lambda nonlocal not or pass raise return try while with yield match case type self cls ",
     " int float str bool bytes list dict set tuple object complex frozenset bytearray range type Exception ValueError TypeError KeyError IndexError RuntimeError OSError ",
     " None True False NotImplemented Ellipsis __name__ __file__ ", SF_TRIPLE | SF_AT | SF_CAPTYPE},
    // GDScript
    {" gd ", NULL, "#", NULL, NULL, NULL,
     " if elif else for while match break continue pass return class class_name extends is in as self signal func static const enum var breakpoint preload await yield assert void and or not super get set when tool onready export ",
     " bool int float String StringName NodePath Vector2 Vector2i Vector3 Vector3i Vector4 Vector4i Color Rect2 Rect2i Transform2D Transform3D Basis Quaternion Plane AABB Projection RID Callable Signal Dictionary Array PackedByteArray PackedInt32Array PackedInt64Array PackedFloat32Array PackedFloat64Array PackedStringArray PackedVector2Array PackedVector3Array PackedColorArray Variant Object Node Node2D Node3D ",
     " null true false PI TAU INF NAN ", SF_TRIPLE | SF_AT | SF_CAPTYPE | SF_DOLLAR},
    // JavaScript / TypeScript
    {" js mjs cjs jsx ts tsx mts cts ", NULL, "//", NULL, "/*", "*/",
     " break case catch class const continue debugger default delete do else export extends finally for from function if import in instanceof let new of return static super switch this throw try typeof var void while with yield async await get set as interface type enum implements namespace declare abstract private protected public readonly keyof infer is satisfies ",
     " string number boolean any unknown never object symbol bigint Array Promise Map Set Object String Number Boolean Date RegExp Error JSON Math Record Partial ",
     " true false null undefined NaN Infinity console window document globalThis ", SF_BTICK | SF_AT | SF_CAPTYPE},
    // Lua
    {" lua luau rockspec ", NULL, "--", NULL, NULL, NULL,
     " and break do else elseif end for function goto if in local not or repeat return then until while self ",
     " string table math io os coroutine utf8 debug package ",
     " nil true false _G _VERSION ", SF_LUA},
    // C / C++ / shaders
    {" c h cc cpp cxx hpp hh hxx ino ipp tpp m mm glsl vert frag geom comp tesc tese hlsl gdshader gdshaderinc shader cu cuh ", NULL, "//", NULL, "/*", "*/",
     C_KW CPP_KW " shader_type render_mode uniform varying in out inout flat smooth precision highp mediump lowp discard ", C_TYPES, C_CONSTS, SF_HASHPRE},
    // Rust
    {" rs ", NULL, "//", NULL, "/*", "*/",
     " as async await break const continue crate dyn else enum extern fn for if impl in let loop match mod move mut pub ref return self Self static struct super trait type union unsafe use where while macro_rules ",
     " i8 i16 i32 i64 i128 isize u8 u16 u32 u64 u128 usize f32 f64 bool char str String Vec Option Result Box Rc Arc HashMap HashSet ",
     " true false None Some Ok Err ", SF_RUST | SF_CAPTYPE},
    // Go
    {" go ", NULL, "//", NULL, "/*", "*/",
     " break case chan const continue default defer else fallthrough for func go goto if import interface map package range return select struct switch type var ",
     " bool byte complex64 complex128 error float32 float64 int int8 int16 int32 int64 rune string uint uint8 uint16 uint32 uint64 uintptr any ",
     " true false nil iota ", SF_BTICK | SF_CAPTYPE},
    // Java / Kotlin / Scala / Groovy / Dart
    {" java kt kts scala groovy gradle dart ", NULL, "//", NULL, "/*", "*/",
     " abstract assert break case catch class const continue default do else enum extends final finally for goto if implements import instanceof interface native new package private protected public return static strictfp super switch synchronized this throw throws transient try volatile while var val fun when object companion data sealed open override internal lateinit by init is in out suspend inline typealias def trait yield late required async await ",
     " boolean byte char double float int long short void String Integer Long Double Boolean Object List Map Set Int Unit Any ",
     " true false null ", SF_AT | SF_CAPTYPE},
    // C#
    {" cs csx ", NULL, "//", NULL, "/*", "*/",
     " abstract as base break case catch checked class const continue default delegate do else enum event explicit extern finally fixed for foreach goto if implicit in interface internal is lock namespace new operator out override params private protected public readonly ref return sealed sizeof stackalloc static struct switch this throw try typeof unchecked unsafe using virtual volatile while async await var get set yield record init where ",
     " bool byte char decimal double float int long object sbyte short string uint ulong ushort void dynamic ",
     " true false null ", SF_HASHPRE | SF_CAPTYPE},
    // Swift
    {" swift ", NULL, "//", NULL, "/*", "*/",
     " associatedtype class deinit enum extension fileprivate func import init inout internal let open operator private protocol public rethrows static struct subscript typealias var break case continue default defer do else fallthrough for guard if in repeat return switch where while as catch is super self Self throw throws try async await some any ",
     " Int Double Float Bool String Character Array Dictionary Set Optional Void ",
     " true false nil ", SF_AT | SF_CAPTYPE | SF_HASHPRE},
    // Zig
    {" zig zon ", NULL, "//", NULL, NULL, NULL,
     " const var fn pub return if else while for switch break continue defer errdefer try catch orelse struct enum union error test comptime inline export extern packed align and or unreachable usingnamespace async await suspend resume ",
     " i8 i16 i32 i64 i128 isize u8 u16 u32 u64 u128 usize f16 f32 f64 bool void type anyerror anytype noreturn ",
     " true false null undefined ", SF_CAPTYPE | SF_AT},
    // PHP
    {" php phtml ", NULL, "//", "#", "/*", "*/",
     " abstract and array as break callable case catch class clone const continue declare default do echo else elseif empty enddeclare endfor endforeach endif endswitch endwhile extends final finally fn for foreach function global goto if implements include include_once instanceof insteadof interface isset list match namespace new or print private protected public readonly require require_once return static switch throw trait try unset use var while xor yield ",
     " int float bool string void mixed object iterable never ",
     " true false null TRUE FALSE NULL ", SF_DOLLAR | SF_CAPTYPE},
    // Ruby
    {" rb rake gemspec ru ", " gemfile rakefile vagrantfile podfile ", "#", NULL, NULL, NULL,
     " alias and begin break case class def defined do else elsif end ensure for if in module next not or redo rescue retry return self super then undef unless until when while yield require attr_accessor attr_reader puts lambda proc ",
     NULL, " nil true false __FILE__ ", SF_CAPTYPE},
    // Shell
    {" sh bash zsh fish ksh ebuild install ", " pkgbuild .bashrc .bash_profile .bash_logout .zshrc .zprofile .zshenv .profile .xinitrc .xprofile config.fish apkbuild ", "#", NULL, NULL, NULL,
     " if then else elif fi case esac for while until do done in function select return break continue local export readonly declare typeset unset set source alias end switch begin not and or ",
     NULL, " true false ", SF_DOLLAR | SF_SHELL},
    // Makefile
    {" mk mak ", " makefile gnumakefile ", "#", NULL, NULL, NULL,
     " ifeq ifneq ifdef ifndef else endif include define endef export override ",
     NULL, NULL, SF_DOLLAR | SF_NOSQ},
    // CMake
    {" cmake ", " cmakelists.txt ", "#", NULL, NULL, NULL,
     " if elseif else endif foreach endforeach while endwhile function endfunction macro endmacro return set unset option project add_executable add_library target_link_libraries target_include_directories find_package include message install cmake_minimum_required ",
     NULL, " ON OFF TRUE FALSE ", SF_DOLLAR | SF_CASEI | SF_NOSQ},
    // Dockerfile
    {" dockerfile containerfile ", " dockerfile containerfile ", "#", NULL, NULL, NULL,
     " from run cmd label maintainer expose env add copy entrypoint volume user workdir arg onbuild stopsignal healthcheck shell as ",
     NULL, NULL, SF_DOLLAR | SF_CASEI},
    // SQL
    {" sql psql ", NULL, "--", NULL, "/*", "*/",
     " select from where and or not insert into values update set delete create table drop alter add column index primary key foreign references join left right inner outer full on as order by group having limit offset union all distinct case when then else end is in like between exists view trigger begin commit rollback transaction default unique check constraint if replace returning with ",
     " int integer bigint smallint text varchar char boolean real float double numeric decimal date time timestamp blob serial json ",
     " null true false ", SF_CASEI},
    // JSON
    {" json jsonc json5 geojson webmanifest har ipynb ", " .babelrc .eslintrc .prettierrc flake.lock ", "//", NULL, "/*", "*/",
     NULL, NULL, " true false null ", SF_JSON},
    // YAML
    {" yaml yml ", " .clang-format .clangd ", "#", NULL, NULL, NULL,
     NULL, NULL, " true false null yes no on off True False Null ~ ", SF_YAML},
    // TOML / INI / systemd / .desktop / Godot scenes
    {" toml ini cfg conf desktop service timer socket mount target path properties env tscn tres godot import inf reg url theme ", " .gitconfig .editorconfig .env .npmrc .gitmodules cargo.lock ", "#", ";", NULL, NULL,
     NULL, NULL, " true false yes no on off null ", SF_INI},
    // HTML / XML
    {" html htm xhtml xml svg plist xsd xsl xslt rss atom csproj vcxproj ui qrc vue svelte astro ", NULL, NULL, NULL, NULL, NULL,
     NULL, NULL, NULL, SF_MARKUP},
    // CSS
    {" css scss sass less ", NULL, "//", NULL, "/*", "*/",
     " important ", NULL, " inherit initial unset none auto ", SF_CSS | SF_DASHID | SF_DOLLAR | SF_AT},
    // diff
    {" diff patch rej ", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, SF_DIFF},
};

static bool sy_idc(char c) { return isalnum((u8)c) || c == '_' || (u8)c >= 0x80; }
static bool sy_ids(char c) { return isalpha((u8)c) || c == '_' || (u8)c >= 0x80; }
static bool sy_at(const char *s, int n, int i, const char *m) {
    if (!m) return false;
    int k = (int)strlen(m);
    return i + k <= n && !memcmp(s + i, m, (size_t)k);
}

static bool sy_word(const char *list, const char *w, int n, bool casei) {
    if (!list || n <= 0 || n > 40) return false;
    char k[44];
    k[0] = ' ';
    for (int i = 0; i < n; i++) k[i + 1] = casei ? (char)tolower((u8)w[i]) : w[i];
    k[n + 1] = ' ', k[n + 2] = 0;
    return strstr(list, k) != NULL;
}

typedef struct { int s, n; u8 c; } SynSpan;
#define SYN_MAX_SPANS 256

static void sy_emit(SynSpan *sp, int *ns, int s, int n, u8 c) {
    if (!sp || n <= 0) return;
    if (*ns && sp[*ns - 1].c == c && sp[*ns - 1].s + sp[*ns - 1].n == s) { sp[*ns - 1].n += n; return; }
    if (*ns == SYN_MAX_SPANS) { sp[*ns - 1].n = s + n - sp[*ns - 1].s; return; } // (full: the rest joins the last)
    sp[(*ns)++] = (SynSpan){s, n, c};
}

// A Lua long bracket at i: [[, [=[, [==[ ... returns its level + 1, or 0.
static int sy_lua_open(const char *s, int n, int i) {
    if (i >= n || s[i] != '[') return 0;
    int j = i + 1;
    while (j < n && s[j] == '=') j++;
    return j < n && s[j] == '[' && j - i < 16 ? j - i : 0;
}

// Colours one line, from the state at its start; returns the state at its end. sp may be NULL (state only).
static u8 syn_line(const SynLang *L, u8 st, const char *s, int n, SynSpan *sp, int *nsp) {
    int i = 0, ns = 0;
    u32 fl = L->flags;
#define EMIT(a, len, c) sy_emit(sp, &ns, (a), (len), (c))
    if (fl & SF_DIFF) {
        u8 c = SC_PLAIN;
        if (sy_at(s, n, 0, "+++") || sy_at(s, n, 0, "---") || sy_at(s, n, 0, "diff ") || sy_at(s, n, 0, "index ")) c = SC_KW;
        else if (n && s[0] == '+') c = SC_ADD;
        else if (n && s[0] == '-') c = SC_DEL;
        else if (sy_at(s, n, 0, "@@")) c = SC_META;
        EMIT(0, n, c);
        if (nsp) *nsp = ns;
        return 0;
    }
    int fns = 0; // the first character that isn't a space
    while (fns < n && (s[fns] == ' ' || s[fns] == '\t')) fns++;
    bool cmd = (fl & SF_SHELL) != 0; // (shell: the next word is a command)
    while (i < n) {
        int k = SS_KIND(st);
        if (k == SS_BCMT || k == SS_MCMT) {
            const char *cl = k == SS_MCMT ? "-->" : L->bclose;
            int j = i;
            while (j < n && !sy_at(s, n, j, cl)) j++;
            if (j >= n) { EMIT(i, n - i, SC_CMT); break; }
            j += (int)strlen(cl);
            EMIT(i, j - i, SC_CMT);
            i = j, st = SS_NORMAL;
            continue;
        }
        if (k == SS_TDQ || k == SS_TSQ || k == SS_BTICK) {
            char q = k == SS_TDQ ? '"' : k == SS_TSQ ? '\'' : '`';
            int qn = k == SS_BTICK ? 1 : 3, j = i;
            bool done = false;
            while (j < n) {
                if (s[j] == '\\') { j += 2; continue; }
                if (s[j] == q && (qn == 1 || (j + 2 < n && s[j + 1] == q && s[j + 2] == q))) { j += qn, done = true; break; }
                j++;
            }
            if (j > n) j = n;
            EMIT(i, j - i, SC_STR);
            i = j;
            if (done) st = SS_NORMAL;
            continue;
        }
        if (k == SS_LSTR || k == SS_LCMT) {
            int lv = SS_LEVEL(st), j = i;
            bool done = false;
            for (; j < n; j++) {
                if (s[j] != ']') continue;
                int e = j + 1, q = 0;
                while (e < n && s[e] == '=') e++, q++;
                if (q == lv - 1 && e < n && s[e] == ']') { j = e + 1, done = true; break; }
            }
            EMIT(i, j - i, k == SS_LCMT ? SC_CMT : SC_STR);
            i = j;
            if (done) st = SS_NORMAL;
            continue;
        }
        char c = s[i];
        if (c == ' ' || c == '\t' || c == '\r') {
            int j = i;
            while (j < n && (s[j] == ' ' || s[j] == '\t' || s[j] == '\r')) j++;
            EMIT(i, j - i, SC_PLAIN);
            i = j;
            continue;
        }
        if (k == SS_TAG) { // inside <tag ...>: attributes and their values
            if (c == '>' || (c == '/' && i + 1 < n && s[i + 1] == '>') || (c == '?' && i + 1 < n && s[i + 1] == '>')) {
                int w = c == '>' ? 1 : 2;
                EMIT(i, w, SC_PLAIN);
                i += w, st = SS_NORMAL;
            } else if (c == '"' || c == '\'') {
                int j = i + 1;
                while (j < n && s[j] != c) j++;
                if (j < n) j++;
                EMIT(i, j - i, SC_STR);
                i = j;
            } else if (sy_ids(c) || c == ':' || c == '@' || c == '#' || c == '[' || c == '(' || c == '*') {
                int j = i + 1;
                while (j < n && (sy_idc(s[j]) || s[j] == '-' || s[j] == ':' || s[j] == '.' || s[j] == ']' || s[j] == ')' || s[j] == '[' || s[j] == '(')) j++;
                EMIT(i, j - i, SC_ATTR);
                i = j;
            } else EMIT(i, 1, SC_PLAIN), i++;
            continue;
        }
        if (fl & SF_MARKUP) {
            if (sy_at(s, n, i, "<!--")) { st = SS_MCMT; EMIT(i, 4, SC_CMT); i += 4; continue; }
            if (c == '<' && i + 1 < n && (sy_ids(s[i + 1]) || s[i + 1] == '/' || s[i + 1] == '!' || s[i + 1] == '?')) {
                int j = i + 1;
                while (j < n && (s[j] == '/' || s[j] == '!' || s[j] == '?')) j++;
                EMIT(i, j - i, SC_PLAIN);
                int t = j;
                while (j < n && (sy_idc(s[j]) || s[j] == '-' || s[j] == ':' || s[j] == '.')) j++;
                EMIT(t, j - t, SC_TAG);
                i = j, st = SS_TAG;
                continue;
            }
            if (c == '&') {
                int j = i + 1;
                while (j < n && j - i < 12 && (isalnum((u8)s[j]) || s[j] == '#')) j++;
                if (j < n && s[j] == ';') { EMIT(i, j + 1 - i, SC_CONST); i = j + 1; continue; }
            }
            int j = i + 1;
            while (j < n && s[j] != '<' && s[j] != '&') j++;
            EMIT(i, j - i, SC_PLAIN);
            i = j;
            continue;
        }
        // comments
        bool hashok = !(fl & SF_SHELL) || i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t' || s[i - 1] == ';';
        if ((sy_at(s, n, i, L->line1) && (L->line1[0] != '#' || hashok)) || (sy_at(s, n, i, L->line2) && (L->line2[0] != '#' || hashok))) {
            int lv = (fl & SF_LUA) ? sy_lua_open(s, n, i + 2) : 0;
            if (lv) { st = (u8)(SS_LCMT | (lv << 4)); EMIT(i, 2 + lv + 1, SC_CMT); i += 2 + lv + 1; continue; }
            if ((fl & SF_INI) && i != fns && (c == ';' || (s[i - 1] != ' ' && s[i - 1] != '\t'))) { EMIT(i, 1, SC_PLAIN); i++; continue; } // (INI: ; only on its own line, # after a space)
            EMIT(i, n - i, SC_CMT);
            break;
        }
        if (L->bopen && sy_at(s, n, i, L->bopen)) {
            int w = (int)strlen(L->bopen);
            st = SS_BCMT;
            EMIT(i, w, SC_CMT);
            i += w;
            continue;
        }
        // keys at the start of a line
        if ((fl & SF_INI) && i == fns) {
            if (c == '[') {
                int j = i;
                while (j < n && s[j] != ']') j++;
                if (j < n) j++;
                EMIT(i, j - i, SC_TAG);
                i = j;
                continue;
            }
            int j = i;
            while (j < n && s[j] != '=' && s[j] != '"' && s[j] != '\'') j++;
            if (j < n && s[j] == '=' && j > i) {
                int e = j;
                while (e > i && (s[e - 1] == ' ' || s[e - 1] == '\t')) e--;
                EMIT(i, e - i, SC_KEY);
                i = e;
                continue;
            }
        }
        if ((fl & SF_YAML) && (i == fns || (i >= 2 && s[i - 2] == '-' && s[i - 1] == ' '))) {
            if (c == '-' && (i + 1 >= n || s[i + 1] == ' ')) { EMIT(i, 1, SC_PLAIN); i++; continue; }
            if (sy_at(s, n, i, "---") || sy_at(s, n, i, "...")) { EMIT(i, n - i, SC_META); break; }
            int j = i;
            if (c == '"' || c == '\'') { j++; while (j < n && s[j] != c) j++; if (j < n) j++; }
            else while (j < n && s[j] != ':' && s[j] != '#' && !(s[j] == ' ' && j + 1 < n && s[j + 1] == '#')) j++;
            if (j > i && j < n && s[j] == ':' && (j + 1 == n || s[j + 1] == ' ' || s[j + 1] == '\t')) { // (j > i: a bare ": " isn't a key)
                EMIT(i, j - i, SC_KEY);
                i = j;
                continue;
            }
        }
        if ((fl & SF_YAML) && (c == '&' || c == '*' || c == '!') && i + 1 < n && sy_idc(s[i + 1])) {
            int j = i + 1;
            while (j < n && (sy_idc(s[j]) || s[j] == '-' || s[j] == '!')) j++;
            EMIT(i, j - i, SC_META);
            i = j;
            continue;
        }
        // strings
        if (c == '"' || (c == '\'' && !(fl & SF_NOSQ)) || (c == '`' && (fl & (SF_BTICK | SF_SHELL)))) {
            if ((fl & SF_TRIPLE) && c != '`' && i + 2 < n && s[i + 1] == c && s[i + 2] == c) {
                st = c == '"' ? SS_TDQ : SS_TSQ;
                EMIT(i, 3, SC_STR);
                i += 3;
                continue;
            }
            if (c == '`' && (fl & SF_BTICK)) { st = SS_BTICK; EMIT(i, 1, SC_STR); i++; continue; }
            if (c == '\'' && (fl & SF_RUST) && i + 1 < n && sy_ids(s[i + 1])) { // 'a lifetime, or 'x' a character
                int j = i + 1;
                while (j < n && sy_idc(s[j])) j++;
                if (j >= n || s[j] != '\'') { EMIT(i, j - i, SC_TYPE); i = j; continue; }
            }
            if (c == '\'' && (fl & SF_YAML) && i > 0 && sy_idc(s[i - 1])) { EMIT(i, 1, SC_PLAIN); i++; continue; } // (don't)
            int j = i + 1;
            while (j < n && s[j] != c) {
                if (s[j] == '\\' && !(fl & SF_YAML && c == '\'')) j++;
                j++;
            }
            if (j < n) j++;
            if (j > n) j = n;
            u8 cl = SC_STR;
            if (fl & SF_JSON) {
                int e = j;
                while (e < n && (s[e] == ' ' || s[e] == '\t')) e++;
                if (e < n && s[e] == ':') cl = SC_KEY;
            }
            EMIT(i, j - i, cl);
            i = j, cmd = false;
            continue;
        }
        if ((fl & SF_LUA) && c == '[') {
            int lv = sy_lua_open(s, n, i);
            if (lv) { st = (u8)(SS_LSTR | (lv << 4)); EMIT(i, lv + 1, SC_STR); i += lv + 1; continue; }
        }
        // numbers
        if (isdigit((u8)c) || (c == '.' && i + 1 < n && isdigit((u8)s[i + 1]) && (i == 0 || !sy_idc(s[i - 1])))) {
            bool hex = c == '0' && i + 1 < n && (s[i + 1] == 'x' || s[i + 1] == 'X');
            int j = i + 1;
            while (j < n) {
                char d = s[j];
                if (isalnum((u8)d) || d == '_' || d == '\'') j++;
                else if (d == '.' && !(j + 1 < n && s[j + 1] == '.') && !(fl & SF_SHELL)) j++;
                else if ((d == '+' || d == '-') && !hex && (s[j - 1] == 'e' || s[j - 1] == 'E')) j++;
                else break;
            }
            if ((fl & SF_CSS) && j < n && s[j] == '%') j++;
            EMIT(i, j - i, SC_NUM);
            i = j, cmd = false;
            continue;
        }
        if (fl & SF_CSS) {
            if (c == '#' && i + 1 < n && isxdigit((u8)s[i + 1])) { // a colour (or an id selector: either way, set apart)
                int j = i + 1;
                while (j < n && sy_idc(s[j])) j++;
                bool col = true;
                for (int q = i + 1; q < j; q++) col = col && isxdigit((u8)s[q]);
                if (col && (j - i == 4 || j - i == 5 || j - i == 7 || j - i == 9)) { EMIT(i, j - i, SC_NUM); i = j; continue; }
            }
            if (i == fns && (sy_ids(c) || c == '-')) { // property: value (not a selector like a:hover {)
                int j = i;
                while (j < n && (sy_idc(s[j]) || s[j] == '-')) j++;
                int e = j;
                while (e < n && s[e] == ' ') e++;
                if (e < n && s[e] == ':' && !memchr(s + e, '{', (size_t)(n - e)) && (e + 1 >= n || s[e + 1] == ' ' || memchr(s + e, ';', (size_t)(n - e)))) {
                    EMIT(i, j - i, SC_KEY);
                    i = j;
                    continue;
                }
            }
            if (c == '.' && i + 1 < n && sy_ids(s[i + 1]) && (i == 0 || !sy_idc(s[i - 1]))) { // .class
                int j = i + 1;
                while (j < n && (sy_idc(s[j]) || s[j] == '-')) j++;
                EMIT(i, j - i, SC_TYPE);
                i = j;
                continue;
            }
        }
        if ((fl & SF_HASHPRE) && c == '#' && i == fns) {
            int j = i + 1;
            while (j < n && s[j] == ' ') j++;
            int w = j;
            while (j < n && sy_idc(s[j])) j++;
            if (j > w) {
                bool inc = sy_at(s, n, w, "include") || sy_at(s, n, w, "import");
                EMIT(i, j - i, SC_META);
                i = j;
                if (inc) {
                    while (i < n && s[i] == ' ') EMIT(i, 1, SC_PLAIN), i++;
                    if (i < n && s[i] == '<') {
                        int e = i;
                        while (e < n && s[e] != '>') e++;
                        if (e < n) e++;
                        EMIT(i, e - i, SC_STR);
                        i = e;
                    }
                }
                continue;
            }
        }
        if ((fl & SF_AT) && c == '@' && i + 1 < n && (sy_ids(s[i + 1]) || s[i + 1] == '-')) {
            int j = i + 1;
            while (j < n && (sy_idc(s[j]) || s[j] == '.' || s[j] == '-')) j++;
            EMIT(i, j - i, SC_META);
            i = j;
            continue;
        }
        if ((fl & SF_DOLLAR) && c == '$' && i + 1 < n) {
            int j = i + 1;
            if (s[j] == '{' || (s[j] == '(' && !(fl & SF_SHELL))) {
                char cl = s[j] == '{' ? '}' : ')';
                while (j < n && s[j] != cl) j++;
                if (j < n) j++;
            } else if (sy_ids(s[j])) {
                while (j < n && (sy_idc(s[j]) || ((fl & (SF_CSS | SF_DASHID)) && s[j] == '-') || (!(fl & (SF_SHELL | SF_CSS)) && s[j] == '/'))) j++;
            } else if (strchr("0123456789#?@*!$-", s[j]) && (fl & SF_SHELL)) j++;
            if (j > i + 1) { EMIT(i, j - i, SC_KEY); i = j, cmd = false; continue; }
        }
        // names
        if (sy_ids(c) || (c == '-' && (fl & SF_DASHID) && i + 1 < n && sy_ids(s[i + 1]))) {
            int j = i + 1;
            while (j < n && (sy_idc(s[j]) || (s[j] == '-' && (fl & (SF_DASHID | SF_SHELL)) && j + 1 < n && sy_idc(s[j + 1])))) j++;
            // Python-style string prefixes: r"..", f'..', b"""..."""
            if ((fl & SF_TRIPLE) && j < n && (s[j] == '"' || s[j] == '\'') && j - i <= 2 && strspn(s + i, "rRbBfFuU") >= (size_t)(j - i)) {
                EMIT(i, j - i, SC_STR);
                i = j;
                continue;
            }
            int wl = j - i;
            bool casei = (fl & SF_CASEI) != 0;
            u8 cl = SC_PLAIN;
            int e = j;
            while (e < n && s[e] == ' ') e++;
            bool call = e < n && s[e] == '(';
            bool member = i > 0 && s[i - 1] == '.';
            if (sy_word(L->kw, s + i, wl, casei) && !member) cl = SC_KW;
            else if (sy_word(L->consts, s + i, wl, casei)) cl = SC_CONST;
            else if (sy_word(L->types, s + i, wl, casei)) cl = SC_TYPE;
            else if ((fl & SF_RUST) && j < n && s[j] == '!' && !(j + 1 < n && s[j + 1] == '=')) cl = SC_FN, j++;
            else if (call || cmd) cl = SC_FN;
            else if ((fl & SF_CAPTYPE) && isupper((u8)c)) {
                bool lower = false;
                for (int q = i + 1; q < i + wl; q++) lower |= islower((u8)s[q]) != 0;
                cl = lower ? SC_TYPE : wl > 1 ? SC_CONST : SC_TYPE;
            } else if (!(fl & (SF_SHELL | SF_CSS | SF_JSON | SF_YAML | SF_INI)) && wl > 1 && isupper((u8)c)) {
                bool lower = false;
                for (int q = i; q < i + wl; q++) lower |= islower((u8)s[q]) != 0;
                if (!lower) cl = SC_CONST; // ALL_CAPS
            }
            if ((fl & SF_SHELL) && cl != SC_KW && j < n && s[j] == '=') cl = SC_KEY; // NAME=value
            if (fl & SF_SHELL) cmd = cl == SC_KW && sy_word(" if then else elif do while until not and or begin time exec sudo ", s + i, wl, false); // (a command follows)
            EMIT(i, j - i, cl);
            i = j;
            continue;
        }
        if ((fl & SF_SHELL) && (c == '|' || c == ';' || c == '&' || c == '(' || c == '`')) cmd = true;
        else if ((fl & SF_SHELL) && c != '\\') cmd = false;
        EMIT(i, 1, SC_PLAIN);
        i++;
    }
#undef EMIT
    if (nsp) *nsp = ns;
    return st;
}

static const SynLang *syn_detect(const char *path, const char *text) {
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    char nm[256], key[264]; // (a file name is at most 255 bytes)
    size_t bl = strlen(base);
    if (bl < sizeof nm) {
        for (size_t i = 0; i <= bl; i++) nm[i] = (char)tolower((u8)base[i]);
        snprintf(key, sizeof key, " %s ", nm);
        for (size_t l = 0; l < ARRAY_COUNT(SYN_LANGS); l++)
            if (SYN_LANGS[l].names && strstr(SYN_LANGS[l].names, key)) return &SYN_LANGS[l];
        if (!strncmp(nm, ".env.", 5) || !strncmp(nm, "dockerfile.", 11)) return &SYN_LANGS[!strncmp(nm, ".env.", 5) ? SL_INI : SL_DOCKER];
        const char *dot = strrchr(nm, '.');
        if (dot && dot[1] && strlen(dot + 1) < 20) {
            snprintf(key, sizeof key, " %s ", dot + 1);
            for (size_t l = 0; l < ARRAY_COUNT(SYN_LANGS); l++)
                if (strstr(SYN_LANGS[l].exts, key)) return &SYN_LANGS[l];
        }
    }
    if (text && text[0] == '#' && text[1] == '!') { // a script without an extension: its #! line
        const char *eol = strchr(text, '\n');
        size_t ln = eol ? (size_t)(eol - text) : strlen(text);
        char sb[128];
        snprintf(sb, sizeof sb, "%.*s", (int)MIN(ln, sizeof sb - 1), text);
        static const struct { const char *w; int lang; } SB[] = {
            {"python", SL_PY}, {"node", SL_JS}, {"deno", SL_JS}, {"bun", SL_JS}, {"lua", SL_LUA}, {"ruby", SL_RUBY}, {"php", SL_PHP},
            {"bash", SL_SH}, {"zsh", SL_SH}, {"fish", SL_SH}, {"/sh", SL_SH}, {" sh", SL_SH}, {"make", SL_MAKE},
        };
        for (size_t q = 0; q < ARRAY_COUNT(SB); q++)
            if (strstr(sb, SB[q].w)) return &SYN_LANGS[SB[q].lang];
    }
    return NULL;
}

// The start state of every line, for the preview on screen (worked out again when it changes).
static struct {
    const void *pv;
    const char *text;
    size_t len;
    char path[PATH_MAX];
    const SynLang *L;
    u8 *st;
    int n;
} g_syn;

static void syn_prepare(const PreviewResult *pv) {
    if (g_syn.pv == pv && g_syn.text == pv->text) return; // (the same preview: forgotten when it's freed, see syn_close)
    size_t len = strlen(pv->text);
    free(g_syn.st);
    g_syn.st = NULL, g_syn.n = 0;
    g_syn.pv = pv, g_syn.text = pv->text, g_syn.len = len;
    snprintf(g_syn.path, sizeof g_syn.path, "%s", pv->path);
    g_syn.L = syn_detect(pv->path, pv->first_line > 1 ? NULL : pv->text);
    if (!g_syn.L) return;
    int lines = 1;
    for (const char *c = pv->text; *c; c++) lines += *c == '\n';
    g_syn.st = malloc((size_t)lines);
    if (!g_syn.st) { g_syn.L = NULL; return; }
    u8 st = 0;
    const char *s = pv->text;
    for (int l = 0; l < lines; l++) {
        g_syn.st[l] = st;
        const char *eol = strchr(s, '\n');
        int n = eol ? (int)(eol - s) : (int)strlen(s);
        st = syn_line(g_syn.L, st, s, n, NULL, NULL);
        if (!eol) { lines = l + 1; break; }
        s = eol + 1;
    }
    g_syn.n = lines;
}

static const u32 SYN_DARK[SC_N] = {0, 0xC678DD, 0x98C379, 0xD19A66, 0x7F848E, 0x61AFEF, 0xE5C07B, 0xD19A66, 0xE06C75, 0xE06C75, 0xD19A66, 0x56B6C2, 0x98C379, 0xE06C75};
static const u32 SYN_LIGHT[SC_N] = {0, 0xA626A4, 0x50A14F, 0x986801, 0xA0A1A7, 0x4078F2, 0xC18401, 0x986801, 0xE45649, 0xE45649, 0x986801, 0x0184BC, 0x50A14F, 0xE45649};

// Draws a slice [slice_off, slice_off + slice_len) of one (tab-expanded) line in syntax colour.
static void syn_draw_slice(Font *fm, f32 x, f32 y, f32 maxw, const char *s, int len, int slice_off, int slice_len,
                           const PreviewResult *pv, int idx, Color plain, bool clip_ellipsis) {
    syn_prepare(pv);
    if (slice_off < 0) slice_off = 0;
    if (slice_off > len) slice_off = len;
    if (slice_off + slice_len > len) slice_len = len - slice_off;
    if (slice_len <= 0 || maxw <= 0) return;
    if (!g_syn.L || idx < 0 || idx >= g_syn.n) {
        if (clip_ellipsis) draw_text_fit(fm, x, y, maxw, s + slice_off, slice_len, plain, 0);
        else draw_text(fm, x, y, s + slice_off, slice_len, plain);
        return;
    }
    SynSpan sp[SYN_MAX_SPANS];
    int ns = 0;
    syn_line(g_syn.L, g_syn.st[idx], s, len, sp, &ns);
    const u32 *pal = theme_is_light(&T) ? SYN_LIGHT : SYN_DARK;
    const char *sub = s + slice_off;
    int lim = slice_len;
    bool cut = clip_ellipsis && text_width(fm, sub, slice_len) > maxw;
    if (cut) {
        fit_tip_offer(fm, x, y, maxw, sub, slice_len);
        f32 avail = maxw - text_width(fm, ELLIPSIS, 3);
        int lo = 0, hi = slice_len;
        while (lo < hi) {
            int mid = (lo + hi + 1) / 2;
            while (mid > lo && ((u8)sub[mid] & 0xC0) == 0x80) mid--;
            if (mid == lo) {
                mid = lo + 1;
                while (mid < hi && ((u8)sub[mid] & 0xC0) == 0x80) mid++;
            }
            if (text_width(fm, sub, mid) <= avail) lo = mid;
            else hi = mid - 1;
        }
        while (lo > 0 && ((u8)sub[lo] & 0xC0) == 0x80) lo--;
        lim = lo;
    }
    int end_off = slice_off + lim;
    f32 px = 0;
    for (int k = 0; k < ns && sp[k].s < end_off; k++) {
        int a = MAX(sp[k].s, slice_off), b = MIN(sp[k].s + sp[k].n, end_off);
        if (b <= a) continue;
        const char *t = s + a;
        int n = b - a;
        bool blank = true;
        for (int q = 0; q < n && blank; q++) blank = t[q] == ' ';
        if (!blank) draw_text(fm, x + px, y, t, n, sp[k].c ? C(pal[sp[k].c]) : plain);
        px += text_width(fm, t, n);
    }
    if (cut) draw_text(fm, x + px, y, ELLIPSIS, 3, plain);
}

// Draws one (tab-expanded) line of pv's text in colour; idx counts lines from the start of pv->text.
static void syn_draw(Font *fm, f32 x, f32 y, f32 maxw, const char *s, int len, const PreviewResult *pv, int idx, Color plain) {
    syn_draw_slice(fm, x, y, maxw, s, len, 0, len, pv, idx, plain, true);
}

_Static_assert(ARRAY_COUNT(SYN_LANGS) == SL_COUNT, "SL_ enum out of step");

static void syn_close(void) {
    free(g_syn.st);
    memset(&g_syn, 0, sizeof g_syn);
}
