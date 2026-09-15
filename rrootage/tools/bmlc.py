#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""bmlc.py — BulletML XML → BMLB 二进制 token 流编译器（PC 端一次性，甩掉 tinyxml）。

产物：每个 XML 一个 .bml（格式见 sim/bml_format.h），外加一个 manifest.txt
记录 (mode, index, file) —— index 即原版 readdir 顺序下的 barragePattern 下标，
由 tools/barrage_order.txt（原版 rr.exe 运行日志 stdout.txt 提取）给定。

忠实性来源：
  * 节点树构建 = bulletmlparser.cpp (build/addContent/addAttribute) + tinyxml 版
    getTree/translateNode 的逐条移植，包括：
      - 属性顺序、"label" 的 IDPool 分配（bullet/action/fire 三个域各自从 0 递增）
      - topActions = label 以 "top" 开头的 action，按文档顺序
      - getTree 的"第一个文本子节点则 setValue 并 break"行为
      - 纯空白文本被丢弃（旧版 tinyxml 的 ignoreWhiteSpace；实测 rr.exe 正常解析
        这些 XML，证明纯空白文本不阻断子元素遍历）
  * 公式编译 = calc.cpp 的 yylex + yyparse（Bison LALR 表逐字移植）。注意该语法
    没有优先级声明 → 所有二元运算符在冲突时 shift（右结合链），
    例如 `1+$rank*5-1` 解析为 `1+($rank*(5-1))`。表数据由 gen_bml_tables.py 提取。

用法：
  python tools/bmlc.py --all                      # 编译全部 5 个模式
  python tools/bmlc.py --xml <file.xml> --out-x <out.bml> [--dump]
  python tools/bmlc.py --dump-all                 # 只打印树（供与 C++ 参考对比）
"""
import os
import sys
import math
import struct
import argparse

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
import bml_tables as T                      # noqa: E402

try:
    from xml.etree import ElementTree as ET
except ImportError:                         # pragma: no cover
    raise SystemExit('need python xml.etree')

# ---------------------------------------------------------------- 常量
NUM, RAND, RANK, PARAM, NEG = 257, 258, 259, 260, 261
YYEMPTY, YYEOF = -2, 0

OP_CONST, OP_RAND, OP_RANK, OP_PARAM = 0, 1, 2, 3
OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_NEG = 4, 5, 6, 7, 8

NAMES = {'bulletml': 19, 'bullet': 0, 'action': 1, 'fire': 2,
         'changeDirection': 3, 'changeSpeed': 4, 'accel': 5, 'wait': 6,
         'repeat': 7, 'bulletRef': 8, 'actionRef': 9, 'fireRef': 10,
         'vanish': 11, 'horizontal': 12, 'vertical': 13, 'term': 14,
         'times': 15, 'direction': 16, 'speed': 17, 'param': 18}
TYPES = {'aim': 1, 'absolute': 2, 'relative': 3, 'sequence': 4}

MODE_DIRS = ['normal', 'reversible', 'morph', 'simple', 'morph_heavy', 'psy']


class FormulaError(Exception):
    pass


# ------------------------------------------------- Q16.48（与 bml_vm.h 的 fix_t 一致）
from decimal import Decimal

def to_fix(x):
    """把一个十进制字面量精确转成 Q16.48 整数（无 float 舍入）。
    用最长 53 位尾数的 double 乘 2^48 会丢低位（360*2^48 需要 57 位），
    所以走 Decimal 精确路径。"""
    d = Decimal(repr(x)) if isinstance(x, float) else Decimal(x)
    return int((d * (1 << 48)).to_integral_value(rounding='ROUND_HALF_UP'))


# ---------------------------------------------------------------- yylex（calc.cpp 逐条移植）
class Lexer(object):
    def __init__(self, s):
        self.s = s + '\n'          # calc(): std::string fml = str + '\n';
        self.i = 0
        self.yylval = 0.0
        self.param_id = Lexer.last_param_id

    last_param_id = 0              # 原版 paramId 是全局静态，跨 calc() 调用保留

    def lex(self):
        s = self.s
        n = len(s)
        # while ((c = *(yyinStr++)) == ' ' || c == '\t');
        while self.i < n and s[self.i] in ' \t':
            self.i += 1
        if self.i >= n:
            return 0, self.yylval
        c = s[self.i]
        if c == '.' or c.isdigit():
            # yyinStr-- 后 sscanf("%lf")
            val, end1 = _sscanf_lf(s, self.i)
            # while ((c = *(++yyinStr)) == '.' || isdigit(c)) {}
            j = self.i
            while j < n and (s[j] == '.' or s[j].isdigit()):
                j += 1
            self.i = j
            self.yylval = val
            return NUM, self.yylval
        if c == '$':
            rest = s[self.i + 1:]
            if rest.startswith('rand'):
                self.i += 5
                return RAND, self.yylval
            if rest.startswith('rank'):
                self.i += 5
                return RANK, self.yylval
            # istringstream(substr(0,1)) >> paramId  —— 失败则保持旧值
            ch = rest[0] if rest else ''
            if ch.isdigit():
                self.param_id = int(ch)
                Lexer.last_param_id = self.param_id
            self.i += 2          # 跳过 '$' 与参数字符
            return PARAM, self.yylval
        # if (c == '\0') return 0;
        if c == '\0':
            return 0, self.yylval
        self.i += 1
        return ord(c), self.yylval


def _sscanf_lf(s, i):
    """模拟 sscanf(str, "%lf", &v) 的前缀解析，返回 (value, end)。"""
    n = len(s)
    j = i
    # 可选符号（本调用点首字符是数字或'.'，符号不会出现，但保持一致）
    if j < n and s[j] in '+-':
        j += 1
    int_digits = 0
    while j < n and s[j].isdigit():
        j += 1
        int_digits += 1
    if j < n and s[j] == '.':
        j += 1
        while j < n and s[j].isdigit():
            j += 1
    if int_digits == 0 and (j == i or s[i] == '.'):
        # ".5" 形式：上面已吃掉数字
        pass
    # 指数部分（C 的 strtod 支持；原版 lexer 之后只跳数字/点，'e' 会成为未知 token）
    k = j
    if k < n and s[k] in 'eE':
        k2 = k + 1
        if k2 < n and s[k2] in '+-':
            k2 += 1
        if k2 < n and s[k2].isdigit():
            while k2 < n and s[k2].isdigit():
                k2 += 1
            j = k2
    try:
        return float(s[i:j]), j
    except ValueError:
        return 0.0, j


# ---------------------------------------------------------------- yyparse（calc.cpp 逐条移植）
def parse_formula(text):
    """返回公式树（嵌套元组）。语法/结合性 100% 由移植的 Bison 表决定。"""
    lx = Lexer(text)
    yyss = []
    yyvs = []
    F = []
    yystate = 0
    yyerrstatus = 0
    yychar = YYEMPTY
    yychar1 = 0
    yylval = 0.0

    while True:
        yyss.append(yystate)                       # yynewstate
        # ---- yybackup ----
        prod = None
        yyn = T.yypact[yystate]
        if yyn != T.YYFLAG:
            if yychar == YYEMPTY:
                yychar, yylval = lx.lex()
            if yychar <= 0:
                yychar1 = 0
                yychar = YYEOF
            else:
                yychar1 = T.yytranslate[yychar]
            y = yyn + yychar1
            if 0 <= y <= T.YYLAST and T.yycheck[y] == yychar1:
                t = T.yytable[y]
                if t > 0:
                    if t == T.YYFINAL:
                        raise FormulaError('unexpected EOF before reduction')
                    if yychar != YYEOF:
                        yychar = YYEMPTY
                    yyvs.append(yylval)
                    if yyerrstatus:
                        yyerrstatus -= 1
                    yystate = t
                    continue                        # goto yynewstate
                if t == 0 or t == T.YYFLAG:
                    raise FormulaError('syntax error in formula %r' % text)
                prod = -t
        if prod is None:
            # yydefault
            prod = T.yydefact[yystate]
            if prod == 0:
                raise FormulaError('syntax error in formula %r' % text)
        # ---- yyreduce ----
        yylen = T.yyr2[prod]
        yyval = yyvs[-yylen] if yylen > 0 else None
        if prod == 4:                              # line: exp '\n' { return f($1); }
            return F[yyvs[-2]]
        elif prod == 5:                            # exp: NUM
            yyval = len(F)
            F.append((OP_CONST, yyvs[-1]))
        elif prod == 6:                            # exp: RAND
            yyval = len(F)
            F.append((OP_RAND,))
        elif prod == 7:                            # exp: RANK
            yyval = len(F)
            F.append((OP_RANK,))
        elif prod == 8:                            # exp: PARAM
            yyval = len(F)
            F.append((OP_PARAM, lx.param_id))
        elif prod in (9, 10, 11, 12):              # exp op exp
            op = {9: OP_ADD, 10: OP_SUB, 11: OP_MUL, 12: OP_DIV}[prod]
            yyval = len(F)
            F.append((op, F[yyvs[-3]], F[yyvs[-1]]))
        elif prod == 13:                           # exp: '-' exp  (setHeadSub)
            yyval = len(F)
            F.append((OP_NEG, F[yyvs[-1]]))
        elif prod == 14:                           # exp: '(' exp ')'
            yyval = yyvs[-2]
        elif prod in (1, 2, 3):
            # P1 input: ε / P2 input: input line / P3 line: '\n' —— 无动作
            pass
        else:
            raise FormulaError('unexpected production %d' % prod)
        if yylen:
            del yyvs[len(yyvs) - yylen:]
            del yyss[len(yyss) - yylen:]
        yyvs.append(yyval)
        yyn2 = T.yyr1[prod]
        st = T.yypgoto[yyn2 - T.YYNTBASE] + yyss[-1]
        if 0 <= st <= T.YYLAST and T.yycheck[st] == yyss[-1]:
            yystate = T.yytable[st]
        else:
            yystate = T.yydefgoto[yyn2 - T.YYNTBASE]


# ---------------------------------------------------------------- XML → 节点树
class Node(object):
    __slots__ = ('name', 'type', 'ref_id', 'formula', 'formula_src', 'children',
                 'idx', 'first_child', 'parent')

    def __init__(self, name):
        self.name = name
        self.type = 0
        self.ref_id = 0xFFFF
        self.formula = None
        self.formula_src = None
        self.children = []
        self.idx = -1
        self.first_child = 0
        self.parent = 0xFFFFFFFF


class Builder(object):
    """BulletMLParser + BulletMLParserTinyXML 的移植。"""

    def __init__(self, path):
        self.path = path
        self.horizontal = False
        self.root = None
        self.ids = {0: {}, 1: {}, 2: {}}     # domain name->id
        self.maxid = {0: 0, 1: 0, 2: 0}
        self.bullet_map = {}
        self.action_map = {}
        self.fire_map = {}
        self.top_actions = []

    # IDPool::getID
    def get_id(self, domain, key):
        m = self.ids[domain]
        if key not in m:
            m[key] = self.maxid[domain]
            self.maxid[domain] += 1
        return m[key]

    def add_attribute(self, elem, node):
        for k, v in elem.attrib.items():
            if k == 'type':
                if v not in TYPES:
                    raise FormulaError('%s: unknown type %r' % (self.path, v))
                node.type = TYPES[v]
            elif k == 'label':
                nm = node.name
                domain = {8: 0, 9: 1, 10: 2}.get(nm, nm)
                i = self.get_id(domain, v)
                if nm == 0:
                    self.bullet_map[i] = node
                elif nm == 1:
                    self.action_map[i] = node
                elif nm == 2:
                    self.fire_map[i] = node
                elif nm in (8, 9, 10):
                    node.ref_id = i
                else:
                    raise FormulaError('%s: tag cannot have label' % self.path)
                if nm == 1 and len(v) >= 3 and v[:3] == 'top':
                    self.top_actions.append(node)

    def get_tree(self, elem, parent):
        tag = _local(elem.tag)
        if tag not in NAMES:
            raise FormulaError('%s: unknown tag %r' % (self.path, tag))
        if tag == 'bulletml':
            for _k, v in elem.attrib.items():
                if v == 'horizontal':
                    self.horizontal = True
            node = Node(19)
            self.root = node
        else:
            node = Node(NAMES[tag])
            self.add_attribute(elem, node)
            if parent is not None:
                parent.children.append(node)
        # 子节点循环（tinyxml 版语义：第一个文本子节点 → setValue 并 break）
        text = elem.text
        if text is not None and text.strip() != '':
            node.formula_src = text
            node.formula = parse_formula(text)
        else:
            for child in elem:
                self.get_tree(child, node)
        return node

    def build(self):
        tree = ET.parse(self.path)
        root = tree.getroot()
        self.get_tree(root, None)
        if self.root is None:
            raise FormulaError('%s: no <bulletml>' % self.path)
        return self.root


def _local(tag):
    return tag.rsplit('}', 1)[-1] if isinstance(tag, str) else tag


# ---------------------------------------------------------------- 序列化
class Packer(object):
    def __init__(self):
        self.nodes = []
        self.fpool = []
        self.fmemo = {}

    # 公式树 → 池索引（后序）
    def emit_formula(self, f):
        key = id(f)
        if key in self.fmemo:
            return self.fmemo[key]
        op = f[0]
        if op == OP_CONST:
            ent = (op, 0, 0, 0, to_fix(f[1]))
        elif op in (OP_RAND, OP_RANK):
            ent = (op, 0, 0, 0, 0)
        elif op == OP_PARAM:
            ent = (op, 0, 0, f[1], 0)
        elif op == OP_NEG:
            ent = (op, self.emit_formula(f[1]), 0, 0, 0)
        else:
            ent = (op, self.emit_formula(f[1]), self.emit_formula(f[2]), 0, 0)
        idx = len(self.fpool)
        self.fpool.append(ent)
        self.fmemo[key] = idx
        return idx

    def flatten(self, root):
        """DFS 编号（父在子前），返回 (nodes, children)"""
        order = []
        stack = [root]
        while stack:
            nd = stack.pop()
            if nd.idx >= 0:
                continue
            nd.idx = len(order)
            order.append(nd)
            for c in reversed(nd.children):
                stack.append(c)
        children = []
        pos = 0
        for nd in order:
            nd.first_child = pos
            pos += len(nd.children)
        for nd in order:
            for c in nd.children:
                children.append(c.idx)
        return order, children

    def pack(self, root, builder):
        order, children = self.flatten(root)
        self.node_count = len(order)
        root.parent = 0xFFFFFFFF
        for nd in order:
            for c in nd.children:
                c.parent = nd.idx
        total_children = sum(len(nd.children) for nd in order)
        out = bytearray()
        out += struct.pack('<11I',
                           0x424C4D42, 1, len(order), len(builder.top_actions),
                           builder.maxid[0], builder.maxid[1], builder.maxid[2],
                           0, 0, 1 if builder.horizontal else 0,
                           total_children)
        nodes_blob = bytearray()
        for nd in order:
            froot = self.emit_formula(nd.formula) if nd.formula is not None else 0xFFFFFFFF
            nodes_blob += struct.pack('<HHIIHHII',
                                      nd.name, nd.type, nd.first_child,
                                      len(nd.children),
                                      nd.ref_id if nd.ref_id != 0xFFFF else 0xFFFF,
                                      0, froot, nd.parent)
        out += nodes_blob
        for c in children:
            out += struct.pack('<I', c)
        for m in (builder.bullet_map, builder.action_map, builder.fire_map):
            n = max(m.keys()) + 1 if m else 0
            for i in range(n):
                if i in m:
                    out += struct.pack('<I', m[i].idx)
                else:
                    raise FormulaError('dangling ref id %d' % i)
        for nd in builder.top_actions:
            out += struct.pack('<I', nd.idx)
        # 公式池（布局见 BmlFNode：op,u8; paramId,u16; lhs,u32; rhs,u32; constQ16,i32）
        for ent in self.fpool:
            op, lhs, rhs, param, cval = ent
            out += struct.pack('<qIIBBH', cval, lhs, rhs, op, 0, param)
        # 回填 formulaCount
        struct.pack_into('<I', out, 7 * 4, len(self.fpool))
        return bytes(out)


def compile_one(path, verbose=False):
    b = Builder(path)
    root = b.build()
    p = Packer()
    blob = p.pack(root, b)
    if verbose:
        sys.stderr.write('%s: nodes=%d formulas=%d top=%d refs(b/a/f)=%d/%d/%d\n' % (
            os.path.basename(path), len(p.nodes) + 0, len(p.fpool), len(b.top_actions),
            b.maxid[0], b.maxid[1], b.maxid[2]))
    return blob, b, p


# ---------------------------------------------------------------- dump（与 C++ 参考对比用）
def dump_tree(b):
    lines = []

    def rec(nd, depth):
        f = ''
        if nd.formula is not None:
            f = ' val=' + dump_formula(nd.formula)
        lines.append('%s%s type=%d ref=%s%s' % (
            '  ' * depth, _name_str(nd.name), nd.type,
            nd.ref_id if nd.ref_id != 0xFFFF else '-', f))
        for c in nd.children:
            rec(c, depth + 1)
    rec(b.root, 0)
    for ta in b.top_actions:
        lines.append('top: ' + str(ta.idx))
    return '\n'.join(lines)


def _name_str(n):
    for k, v in NAMES.items():
        if v == n:
            return '<%s>' % k
    return '<%d>' % n


def dump_formula(f):
    op = f[0]
    if op == OP_CONST:
        return repr(f[1])
    if op == OP_RAND:
        return '$rand'
    if op == OP_RANK:
        return '$rank'
    if op == OP_PARAM:
        return '$%d' % f[1]
    if op == OP_NEG:
        return '(-%s)' % dump_formula(f[1])
    sym = {OP_ADD: '+', OP_SUB: '-', OP_MUL: '*', OP_DIV: '/'}[op]
    return '(%s %s %s)' % (dump_formula(f[1]), sym, dump_formula(f[2]))


# ---------------------------------------------------------------- 模式打包
def load_barrage_order(path):
    """读取 readdir 顺序（每行一个 mode/name.xml）。返回 {mode: [name,...]}

    这个顺序就是原版 barragePattern[mode][idx] 的下标 —— rr.c 用 readdir 顺序加载，
    而 boss.cc 的 `barrageIdx = randN(barragePatternNum[type])` 直接吃这个下标。
    实测本机 `os.listdir()` 与 rr.exe 日志（stdout.txt）逐项一致，所以默认直接用它，
    tools/barrage_order.txt 只是留档（由 --write-order 生成，供审计/异机复现）。
    """
    order = {}
    if not os.path.exists(path):
        return order
    for line in open(path, encoding='utf-8', errors='replace'):
        line = line.strip()
        if not line or line.startswith('---'):
            continue
        if '/' in line:
            mode, name = line.split('/', 1)
            order.setdefault(mode, []).append(name)
    return order


def listdir_order(rr_dir, mode):
    """原版 readdir 顺序 = os.listdir 顺序（已实测一致，不要排序！）"""
    return [f for f in os.listdir(os.path.join(rr_dir, mode)) if f.endswith('.xml')]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--rr-dir', default=os.path.join(_HERE, '..', '..', '..',
                    'tmp', 'vendor_review', 'rrootage'))
    ap.add_argument('--order', default=os.path.join(_HERE, 'barrage_order.txt'))
    ap.add_argument('--out-dir', default=os.path.join(_HERE, '..', 'sim', 'barrage'))
    ap.add_argument('--all', action='store_true')
    ap.add_argument('--xml')
    ap.add_argument('--out-x')
    ap.add_argument('--dump', action='store_true')
    ap.add_argument('--dump-all', action='store_true')
    args = ap.parse_args()

    if args.xml:
        blob, b, p = compile_one(args.xml)
        if args.dump:
            print(dump_tree(b))
        if args.out_x:
            open(args.out_x, 'wb').write(blob)
            print('wrote %s (%d bytes)' % (args.out_x, len(blob)))
        return

    rr = os.path.abspath(args.rr_dir)
    order = load_barrage_order(os.path.abspath(args.order))
    if args.dump_all:
        for mode in MODE_DIRS:
            names = order.get(mode) or listdir_order(rr, mode)
            for i, nm in enumerate(names):
                path = os.path.join(rr, mode, nm)
                _blob, b, _p = compile_one(path)
                print('==== %s/%s (#%d)' % (mode, nm, i))
                print(dump_tree(b))
        return

    out_dir = os.path.abspath(args.out_dir)
    total = 0
    manifest = []
    for mode in MODE_DIRS:
        names = order.get(mode) or listdir_order(rr, mode)
        d = os.path.join(out_dir, mode)
        os.makedirs(d, exist_ok=True)
        for i, nm in enumerate(names):
            path = os.path.join(rr, mode, nm)
            blob, b, p = compile_one(path)
            out = os.path.join(d, nm[:-4] + '.bml')
            open(out, 'wb').write(blob)
            total += 1
            manifest.append('%s %d %s' % (mode, i, nm))
            print('%-46s -> %6d bytes  nodes=%3d formulas=%3d refs(b/a/f)=%d/%d/%d' % (
                mode + '/' + nm, len(blob), p.node_count, len(p.fpool),
                b.maxid[0], b.maxid[1], b.maxid[2]))
    with open(os.path.join(out_dir, 'manifest.txt'), 'w', encoding='utf-8') as f:
        f.write('# mode index name  —— index 即原版 readdir 顺序下的 barragePattern 下标\n')
        f.write('\n'.join(manifest) + '\n')
    print('compiled %d barrage files into %s (manifest.txt written)' % (total, out_dir))


if __name__ == '__main__':
    main()
