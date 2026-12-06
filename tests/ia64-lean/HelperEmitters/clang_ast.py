# SPDX-License-Identifier: GPL-2.0-or-later
"""Read the C frontend's normalized TCG helper wrapper and metadata nodes."""

from dataclasses import dataclass
import json
import operator
import re


def objects(path):
    with path.open() as file:
        lines = []
        for line in file:
            lines.append(line)
            if line.startswith("}"):
                yield json.loads("".join(lines))
                lines.clear()
    if lines:
        raise ValueError(f"Truncated Clang JSON dump {path.name}")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def children(node):
    return node.get("inner", [])


def unwrap(node):
    while node["kind"] in {"ImplicitCastExpr", "CStyleCastExpr", "ParenExpr", "ConstantExpr"}:
        if node["kind"] == "CStyleCastExpr":
            require(node.get("castKind") == "NullToPointer", "Unexpected explicit C cast")
        elif node["kind"] == "ImplicitCastExpr":
            require(node.get("castKind") in {
                "NoOp", "LValueToRValue", "FunctionToPointerDecay", "NullToPointer",
                "IntegralCast", "BitCast", "ArrayToPointerDecay",
            }, "Unexpected implicit C cast")
        (node,) = children(node)
    return node


def ref(node, kind):
    node = unwrap(node)
    require(node["kind"] == "DeclRefExpr", f"Expected direct reference to {kind}")
    declaration = node["referencedDecl"]
    require(declaration["kind"] == kind, f"Expected {kind} declaration")
    return declaration


@dataclass(frozen=True)
class Operand:
    parameter: int
    conversion: str


@dataclass(frozen=True)
class Wrapper:
    name: str
    call_arity: int
    target_metadata: str
    passed_metadata: str
    params: tuple
    result: Operand | None
    inputs: tuple


def operand(node, parameters):
    node = unwrap(node)
    require(node["kind"] == "CallExpr", "Expected a pure temp handle conversion")
    callee, arg = children(node)
    name = ref(callee, "FunctionDecl")["name"]
    match = re.fullmatch(r"tcgv_(i32|i64|i128|ptr)_temp", name)
    require(match is not None, f"Unrecognized handle conversion {name}")
    require(arg.get("castKind") == "LValueToRValue" and
            children(arg)[0]["kind"] == "DeclRefExpr", "Temp parameter was transformed")
    param = ref(arg, "ParmVarDecl")
    return Operand(parameters[param["id"]], match[1])


def wrapper(node):
    parameters = [parameter for parameter in children(node) if parameter["kind"] == "ParmVarDecl"]
    params = tuple(parameter["type"]["qualType"] for parameter in parameters)
    indexes = {parameter["id"]: index for index, parameter in enumerate(parameters)}
    body = [part for part in children(node) if part["kind"] != "ParmVarDecl"]
    require(len(body) == 1 and body[0]["kind"] == "CompoundStmt", "Expected one C function body")
    (call,) = children(body[0])
    require(call["kind"] == "CallExpr", "Wrapper has a non-call effect")
    callee, target, meta, ret, *args = children(call)
    match = re.fullmatch(r"tcg_gen_call([0-7])", ref(callee, "FunctionDecl")["name"])
    require(match is not None and int(match[1]) == len(args), "Unexpected TCG call arity")
    target = unwrap(target)
    require(target["kind"] == "MemberExpr" and target["name"] == "func" and not target["isArrow"],
            "Wrapper target is not the helper record's function")
    (target_ref,) = children(target)
    meta = unwrap(meta)
    require(meta["kind"] == "UnaryOperator" and meta["opcode"] == "&",
            "Helper record not passed by address")
    (meta_ref,) = children(meta)
    null = ret.get("castKind") == "NullToPointer" and unwrap(ret).get("value") == "0"
    return Wrapper(node["name"], int(match[1]), ref(target_ref, "VarDecl")["name"],
                   ref(meta_ref, "VarDecl")["name"], params,
                   None if null else operand(ret, indexes),
                   tuple(operand(arg, indexes) for arg in args))


@dataclass(frozen=True)
class Metadata:
    record: str
    target: str
    prototype: str
    label: str
    type_mask: int
    flags: int


def integer(node):
    node = unwrap(node)
    if node["kind"] == "IntegerLiteral":
        return int(node["value"])
    require(node["kind"] == "BinaryOperator", "Nonconstant helper metadata")
    ops = {"|": operator.or_, "<<": operator.lshift, "*": operator.mul}
    left, right = children(node)
    return ops[node["opcode"]](integer(left), integer(right))


def metadata(node):
    (body,) = children(node)
    target, name, zero, type_mask, flags, *rest = children(body)
    require(zero["kind"] == "ImplicitValueInitExpr" and
            all(field["kind"] == "ImplicitValueInitExpr" for field in rest),
            "Unexpected initialized host call layout")
    reference = ref(target, "FunctionDecl")
    literal = unwrap(name)
    require(literal["kind"] == "StringLiteral", "Missing helper label")
    return Metadata(node["name"], reference["name"], reference["type"]["qualType"],
                    json.loads(literal["value"]), integer(type_mask), integer(flags))


def collect(path, expected, kind):
    records = {}
    prefix, parse, marker = (("gen_helper_", wrapper, "CompoundStmt") if kind == "wrappers"
                             else ("helper_info_", metadata, "InitListExpr"))
    for node in objects(path):
        name = node.get("name", "")
        if (name not in expected or
                not any(part["kind"] == marker for part in children(node))):
            continue
        helper = name.removeprefix(prefix)
        require(helper not in records, f"Duplicate definition of {name}")
        records[helper] = parse(node)
    require({prefix + name for name in records} == expected,
            f"Missing Clang {kind} definitions: {expected - {prefix + name for name in records}}")
    return records
