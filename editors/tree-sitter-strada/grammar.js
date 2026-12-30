/**
 * Tree-sitter grammar for the Strada programming language.
 * https://github.com/strada-lang/strada-lang
 *
 * External scanner (src/scanner.c) supplies: heredoc bodies (tag-stack
 * state machine), raw __C__ / extern "C" block bodies (balanced braces,
 * C-string/comment aware), and column-0 POD blocks.
 */

const PREC = {
  LOW_OR: -3,
  LOW_AND: -2,
  LOW_NOT: -1,
  ASSIGN: 1,
  TERNARY: 2,
  OR: 3,
  AND: 4,
  RANGE: 5,
  EQUALITY: 6,
  RELATIONAL: 7,
  MATCH: 8,
  ADDITIVE: 9,
  MULTIPLICATIVE: 10,
  POWER: 11,
  UNARY: 12,
  POSTFIX: 13,
};

const LIST_OPERATORS = [
  'print', 'say', 'printf', 'sprintf', 'join', 'push', 'unshift', 'splice',
  'die', 'warn', 'split', 'reverse', 'open',
];

const TYPES = [
  'int', 'num', 'str', 'scalar', 'array', 'hash', 'void', 'dynamic',
  'int8', 'int16', 'uint8', 'byte', 'uint16', 'uint32', 'uint64',
  'size_t', 'char', 'float', 'double', 'long_double',
];

module.exports = grammar({
  name: 'strada',

  externals: $ => [
    $.heredoc_start,
    $.heredoc_body,
    $.c_block_body,
    $.pod,
    $._block_end,   // zero width, in front of the `}` that ends a statement without `;`
  ],

  extras: $ => [
    /\s/,
    $.comment,
    $.block_comment,
    $.pod,
    $.heredoc_body,
  ],

  word: $ => $.identifier,

  // say ("a") . "b": the parentheses are the call's (as in Perl)
  conflicts: $ => [
    // `my (undef, $x) = LIST;` or a `my (...)` inside an expression
    [$.variable_declaration, $._my_list_item],
    [$._any_variable, $._my_list_item],
    [$._any_variable, $._sigil_variable],   // local $h{k} / local $h{a}{b}
    [$.variable_declaration, $._primary_expression],
    [$.argument_list, $.parenthesized],
    [$.argument_list, $._list_item],
    [$.comma_list, $._list_item],           // map { $a, 1 } @l: a block or a hash
  ],

  rules: {
    source_file: $ => repeat($._statement),

    // ------------------------------------------------------- statements

    _statement: $ => choice(
      $.package_statement,
      $.use_statement,
      $.import_statement,
      $.version_statement,
      $.function_definition,
      $.extern_function,
      $.has_declaration,
      $.method_modifier,
      $.variable_declaration,
      $.local_element,
      $.destructuring_declaration,
      $.const_declaration,
      $.struct_definition,
      $.enum_definition,
      $.if_statement,
      $.unless_statement,
      $.while_statement,
      $.until_statement,
      $.for_statement,
      $.foreach_statement,
      $.do_while_statement,
      $.try_statement,
      $.return_statement,
      $.throw_statement,
      $.next_statement,
      $.last_statement,
      $.redo_statement,
      $.goto_statement,
      $.switch_statement,
      $.inherit_statement,
      $.begin_block,
      $.end_block,
      $.c_block,
      $.extern_c_block,
      $.labeled_statement,
      $.block,
      $.expression_statement,
      ';',
    ),

    switch_statement: $ => seq(
      'switch', '(', field('value', $._expression), ')',
      '{',
      repeat($.case_clause),
      '}',
    ),

    // Case values are restricted to simple forms: a full expression would
    // let `case $x { ... }` parse the block as a hash subscript on $x.
    case_clause: $ => choice(
      seq('case', field('value', $._case_value), $.block),
      seq('default', $.block),
    ),

    _case_value: $ => choice(
      $.number,
      $.string,
      $.scalar_variable,
      $.namespaced_identifier,
      $.identifier,
      seq('-', $.number),
    ),

    inherit_statement: $ => seq(
      'inherit',
      choice($.argument_list, $.package_name),
      ';',
    ),

    package_statement: $ => seq(
      choice('package', 'extends', 'with'),
      field('name', $.package_name),
      repeat(seq(',', field('name', $.package_name))),
      ';',
    ),

    use_statement: $ => seq(
      choice('use', 'no'),
      choice(
        seq('lib', field('path', $.string)),
        seq('strict', optional(field('category', $.string))),
        seq('overload', $._expression_list),
        seq(field('module', $.package_name), optional(choice($.qw_list, field('arguments', $.argument_list)))),
        field('path', $.string),
      ),
      ';',
    ),

    import_statement: $ => seq(
      choice('import_lib', 'import_object', 'import_archive', 'link_lib'),
      field('path', $.string),
      ';',
    ),

    version_statement: $ => seq('version', $.string, ';'),

    function_definition: $ => seq(
      optional(choice('private', 'async')),
      optional(choice('private', 'async')),
      choice('func', 'fn'),
      field('name', $.function_name),
      optional(field('parameters', $.parameter_list)),
      optional(field('return_type', $.type)),
      repeat(field('attribute', $.function_attribute)),
      field('body', $.block),
    ),

    // func name(...) :Index :Path('a/b') { }  The argument is raw text on
    // one line, directly after the name; quoted parts may hold parentheses.
    function_attribute: $ => seq(
      ':',
      field('name', $.identifier),
      optional(field('argument', $.attribute_argument)),
    ),

    attribute_argument: _ => token.immediate(
      /\((?:[^()'"\n]|'(?:[^'\\\n]|\\.)*'|"(?:[^"\\\n]|\\.)*"|\([^()\n]*\))*\)/,
    ),

    extern_function: $ => seq(
      'extern',
      choice('func', 'fn'),
      field('name', $.function_name),
      field('parameters', $.parameter_list),
      optional(field('return_type', $.type)),
      choice(';', field('body', $.block)),
    ),

    method_modifier: $ => seq(
      choice('before', 'after', 'around'),
      field('method', $.string),
      choice('func', 'fn'),
      optional(field('parameters', $.parameter_list)),
      optional(field('return_type', $.type)),
      field('body', $.block),
    ),

    parameter_list: $ => seq(
      '(',
      optional(sepBy(',', $.parameter)),
      ')',
    ),

    parameter: $ => seq(
      optional(field('type', $.type)),
      optional('...'),
      field('name', $._any_variable),
      optional(seq('=', field('default', $._expression))),
    ),

    has_declaration: $ => seq(
      'has',
      choice('ro', 'rw'),
      optional(field('type', $.type)),
      field('name', $.scalar_variable),
      optional(seq('(', sepBy(',', $._has_attribute), ')')),
      optional(seq('=', field('default', $._expression))),
      ';',
    ),

    _has_attribute: $ => choice(
      'required',
      'lazy',
      seq('builder', '=>', $.string),
    ),

    variable_declaration: $ => seq(
      choice('my', 'our', 'local'),
      choice(
        seq(
          optional(field('type', $.type)),
          field('name', $._any_variable),
          optional(choice(
            seq('[', $._expression_list, ']'),
            seq('{', $._expression_list, '}'),
          )),
          optional(seq('=', field('value', $._expression))),
        ),
        seq(
          '(',
          sepBy(',', choice(seq(optional($.type), $._any_variable), 'undef')),
          ')',
          '=',
          field('value', $._expression),
        ),
      ),
      optional($.statement_modifier),
      $._semi,
    ),

    // local $a[1] = V;   local $r->{a}{b} = V;
    local_element: $ => prec.dynamic(-1, seq(
      'local',
      $._expression,
      optional($.statement_modifier),
      $._semi,
    )),

    destructuring_declaration: $ => seq(
      '(',
      'my', optional($.type), $._any_variable,
      repeat(seq(',', optional('my'), optional($.type), $._any_variable)),
      ')',
      '=',
      field('value', $._expression),
      $._semi,
    ),

    const_declaration: $ => seq(
      'const',
      optional(field('type', $.type)),
      field('name', choice($.identifier, $.scalar_variable)),
      '=',
      field('value', $._expression),
      ';',
    ),

    struct_definition: $ => seq(
      'struct',
      field('name', $.identifier),
      '{',
      repeat(seq(
        field('field_type', $.type),
        field('field_name', choice($.identifier, $.scalar_variable)),
        optional(choice(';', ',')),
      )),
      '}',
    ),

    enum_definition: $ => seq(
      'enum',
      field('name', $.identifier),
      '{',
      sepBy(',', seq($.identifier, optional(seq('=', $._expression)))),
      optional(','),
      '}',
    ),

    if_statement: $ => seq(
      'if', '(', field('condition', $._expression), ')',
      field('consequence', $.block),
      repeat($.elsif_clause),
      optional($.else_clause),
    ),

    unless_statement: $ => seq(
      'unless', '(', field('condition', $._expression), ')',
      field('consequence', $.block),
      repeat($.elsif_clause),
      optional($.else_clause),
    ),

    elsif_clause: $ => seq(
      choice('elsif', seq('else', 'if')),
      '(', field('condition', $._expression), ')',
      $.block,
    ),

    else_clause: $ => seq('else', $.block),

    while_statement: $ => seq(
      'while', '(', field('condition', $._expression), ')', $.block,
    ),

    until_statement: $ => seq(
      'until', '(', field('condition', $._expression), ')', $.block,
    ),

    for_statement: $ => seq(
      choice('for', 'foreach'), '(',
      choice($.variable_declaration, seq(optional($._expression), ';')),
      optional($._expression), ';',
      optional($._expression_list),
      ')', $.block,
    ),

    foreach_statement: $ => choice(
      seq(
        'foreach',
        optional(seq(optional('my'), optional($.type), $._any_variable)),
        '(', $._expression_list, ')',
        $.block,
      ),
      // Perl-style `for my $x (@list)` — the variable disambiguates from
      // the C-style for_statement.
      seq(
        'for',
        seq(optional('my'), optional($.type), $._any_variable),
        '(', $._expression_list, ')',
        $.block,
      ),
      // for (LIST): over $_ (no semicolon inside the parentheses)
      seq('for', '(', $._expression_list, ')', $.block),
    ),

    do_while_statement: $ => prec(1, seq(
      'do', $.block,
      choice('while', 'until'),
      '(', $._expression, ')', $._semi,
    )),

    try_statement: $ => seq(
      'try', $.block,
      repeat($.catch_clause),
      optional($.finally_clause),
    ),

    catch_clause: $ => seq(
      'catch',
      '(',
      optional(field('class', $.package_name)),
      field('variable', $.scalar_variable),
      ')',
      $.block,
    ),

    finally_clause: $ => seq('finally', $.block),

    return_statement: $ => seq(
      'return',
      optional(choice($._expression, $.comma_list)),
      optional($.statement_modifier),
      $._semi,
    ),

    // return $a, $b;   map { $_, 1 } @l   the list needs no parentheses
    comma_list: $ => seq(
      $._expression, ',',
      optional(seq($._list_item, repeat(seq(',', $._list_item)), optional(','))),
    ),

    throw_statement: $ => seq('throw', $._expression, $._semi),

    next_statement: $ => seq(
      'next', optional(alias($.identifier, $.label)),
      optional($.statement_modifier), $._semi,
    ),

    last_statement: $ => seq(
      'last', optional(alias($.identifier, $.label)),
      optional($.statement_modifier), $._semi,
    ),

    redo_statement: $ => seq(
      'redo', optional(alias($.identifier, $.label)), $._semi,
    ),

    goto_statement: $ => seq('goto', alias($.identifier, $.label), $._semi),

    // the last statement of a block may leave the `;` out
    _semi: $ => choice(';', $._block_end),

    begin_block: $ => seq('BEGIN', $.block),
    end_block: $ => seq('END', $.block),

    c_block: $ => seq('__C__', '{', optional($.c_block_body), '}'),

    extern_c_block: $ => seq(
      'extern', '"C"', '{', optional($.c_block_body), '}',
    ),

    labeled_statement: $ => prec(1, seq(
      field('label', alias($.identifier, $.label)),
      ':',
      $._statement,
    )),

    block: $ => seq('{', repeat($._statement), '}'),

    expression_statement: $ => seq(
      $._expression,
      optional($.statement_modifier),
      $._semi,
    ),

    statement_modifier: $ => seq(
      choice('if', 'unless', 'while', 'until', 'for', 'foreach'),
      $._expression,
    ),

    // ------------------------------------------------------ expressions

    _expression: $ => choice(
      $.assignment_expression,
      $.ternary_expression,
      $.binary_expression,
      $.unary_expression,
      $.update_expression,
      $.match_expression,
      $.await_expression,
      $.file_test_expression,
      $.block_call,
      $.list_operator_call,
      $._postfix_expression,
    ),

    // List operators, with or without parentheses (Perl):
    //   push @a, 1;   say "x";   my $s = join ",", @a;   say STDERR "x";
    // The names are keywords here, so the call form say(...) is this rule too.
    list_operator_call: $ => choice(
      prec.dynamic(2, prec(PREC.POSTFIX, seq(
        field('function', choice(...LIST_OPERATORS)),
        field('arguments', $.argument_list),
      ))),
      prec.right(PREC.ASSIGN, seq(
        field('function', choice(...LIST_OPERATORS)),
        optional(choice(
          // print STDERR "x" / say $fh "x": a handle in front, no comma
          seq(
            field('handle', choice($.special_variable, $.scalar_variable)),
            field('argument', choice($.string, $.scalar_variable, $.array_variable, $.number, $.heredoc, $.call_expression, $.list_operator_call, $.parenthesized)),
            repeat(seq(',', field('argument', $._list_item))),
          ),
          seq(
            field('argument', $._list_item),
            repeat(seq(',', field('argument', $._list_item))),
          ),
        )),
      )),
    ),

    await_expression: $ => prec.right(PREC.UNARY, seq('await', $._expression)),

    file_test_expression: $ => prec.right(PREC.UNARY, seq(
      field('operator', choice('-e', '-f', '-d', '-r', '-w', '-x', '-s', '-z', '-l')),
      $._expression,
    )),

    // map { ... } @list, grep { ... } (1..10), sort { $a <=> $b } @arr,
    // sort @arr / sort keys(%h), plus the plain call forms sort(@a) / map($fn, @a).
    block_call: $ => prec.right(PREC.POSTFIX, choice(
      seq(
        field('function', choice('map', 'grep')),
        choice(
          seq(
            field('block', alias($.brace_body, $.block)),
            optional(field('argument', $._expression)),
          ),
          // map({ ... } LIST)
          prec.dynamic(1, seq(
            '(',
            field('block', alias($.brace_body, $.block)),
            field('argument', $._list_item), repeat(seq(',', $._list_item)), optional(','),
            ')',
          )),
          field('arguments', $.argument_list),
        ),
      ),
      seq(
        field('function', 'sort'),
        choice(
          seq(
            field('block', alias($.brace_body, $.block)),
            optional(field('argument', $._expression)),
          ),
          field('argument', $._expression),
        ),
      ),
    )),

    brace_body: $ => prec(1, seq(
      '{',
      repeat($._statement),
      optional(seq($.comma_list, optional(';'))),
      '}',
    )),

    assignment_expression: $ => prec.right(PREC.ASSIGN, seq(
      field('left', $._expression),
      field('operator', choice(
        '=', '+=', '-=', '*=', '/=', '.=', '%=', '**=', '//=', 'x=',
        '||=', '&&=', '|=', '&=', '^=', '<<=', '>>=',
      )),
      field('right', $._expression),
    )),

    ternary_expression: $ => prec.right(PREC.TERNARY, seq(
      field('condition', $._expression),
      '?', field('consequence', $._expression),
      ':', field('alternative', $._expression),
    )),

    binary_expression: $ => {
      const table = [
        // Perl's low-precedence words, below assignment
        [PREC.LOW_OR, choice('or', 'xor')],
        [PREC.LOW_AND, 'and'],
        [PREC.OR, choice('||', '//')],
        [PREC.AND, '&&'],
        [PREC.EQUALITY, choice('==', '!=', '<=>', 'eq', 'ne', 'cmp')],
        [PREC.RELATIONAL, choice('<', '>', '<=', '>=', 'lt', 'gt', 'le', 'ge')],
        [PREC.ADDITIVE, choice('+', '-', '.')],
        [PREC.MULTIPLICATIVE, choice('*', '/', '%', 'x')],
        [PREC.RANGE, '..'],
        [PREC.RANGE, choice('&', '|', '^', '<<', '>>')],
      ];
      return choice(
        ...table.map(([p, op]) => prec.left(p, seq(
          field('left', $._expression),
          field('operator', op),
          field('right', $._expression),
        ))),
        // X or return / next / last / redo
        ...[[PREC.LOW_OR, 'or'], [PREC.LOW_AND, 'and'], [PREC.OR, choice('||', '//')], [PREC.AND, '&&']].map(([p, op]) => prec.left(p, seq(
          field('left', $._expression),
          field('operator', op),
          field('right', $.control_exit),
        ))),
        prec.right(PREC.POWER, seq(
          field('left', $._expression),
          field('operator', '**'),
          field('right', $._expression),
        )),
      );
    },

    match_expression: $ => prec.left(PREC.MATCH, seq(
      field('left', $._expression),
      field('operator', choice('=~', '!~')),
      field('right', choice($.regex_m, $.regex, $.substitution, $.transliteration, $._expression)),
    )),

    control_exit: $ => prec.right(PREC.LOW_OR, choice(
      seq('return', optional($._expression)),
      seq(choice('next', 'last', 'redo'), optional(alias($.identifier, $.label))),
    )),

    unary_expression: $ => choice(
      prec.right(PREC.UNARY, seq(
        field('operator', choice('!', '-', '+', '\\', '~')),
        field('operand', $._expression),
      )),
      prec.right(PREC.LOW_NOT, seq(
        field('operator', 'not'),
        field('operand', $._expression),
      )),
    ),

    update_expression: $ => prec.right(PREC.UNARY, choice(
      seq(choice('++', '--'), $._expression),
      prec.left(PREC.POSTFIX, seq($._expression, choice('++', '--'))),
    )),

    _postfix_expression: $ => choice(
      $.call_expression,
      $.code_call,
      $.method_call,
      $.arrow_index,
      $.element_access,
      $.slice_access,
      $._primary_expression,
    ),

    call_expression: $ => prec(PREC.POSTFIX, seq(
      field('function', choice(
        $.identifier,
        $.namespaced_identifier,
        // ::func() — current-package-qualified call
        alias(token(/::[A-Za-z_][A-Za-z0-9_]*/), $.namespaced_identifier),
      )),
      field('arguments', $.argument_list),
    )),

    // &$f(ARGS), &{EXPR}(ARGS), &f(ARGS); without (ARGS) it passes @_ on
    code_call: $ => prec.right(PREC.POSTFIX, seq(
      field('function', choice(
        token(/&\$[A-Za-z_][A-Za-z0-9_]*/),
        token(/&[A-Za-z_][A-Za-z0-9_]*(::[A-Za-z_][A-Za-z0-9_]*)*/),
        seq(token(/&\{/), $._expression, '}'),
      )),
      optional(field('arguments', $.argument_list)),
    )),

    method_call: $ => prec.left(PREC.POSTFIX, seq(
      field('object', $._postfix_expression),
      '->',
      field('method', choice($.identifier, $.scalar_variable)),
      optional(field('arguments', $.argument_list)),
    )),

    arrow_index: $ => prec.left(PREC.POSTFIX, seq(
      field('object', $._postfix_expression),
      '->',
      choice(
        seq('{', choice($._expression, $._word_key), '}'),
        seq('[', $._expression, ']'),
        $.argument_list,
      ),
    )),

    element_access: $ => prec(PREC.POSTFIX, seq(
      field('object', choice(
        $._sigil_variable, $.element_access, $.arrow_index, $.method_call,
        $.call_expression,
      )),
      choice(
        seq('{', choice($._expression, $._word_key), '}'),
        seq('[', $._expression, ']'),
      ),
    )),

    slice_access: $ => prec(PREC.POSTFIX + 1, seq(
      field('object', choice($.array_variable, $.hash_variable, $.dereference, $.parenthesized)),
      choice(
        seq('[', $._expression_list, ']'),
        seq('{', $._expression_list, '}'),
      ),
    )),

    argument_list: $ => seq(
      '(',
      optional(sepBy(',', choice(seq('...', $._expression), $._expression, alias($.empty_regex, $.regex)))),
      optional(','),
      ')',
    ),

    // an item may be a spread: (0, ...@a, 9), [...$ref]
    _list_item: $ => choice(seq('...', $._expression), $._expression),

    _expression_list: $ => prec.left(seq(
      $._list_item,
      repeat(seq(',', $._list_item)),
      optional(','),
    )),

    // `my $x` inside an if/while condition: `while (defined(my $l = <$fh>))`
    my_expression: $ => prec(-1, seq('my', optional(field('type', $.type)),
      field('name', choice($.scalar_variable, $.array_variable, $.hash_variable, $.my_list)))),

    // `if (my ($k, $v) = $s =~ /(..)=(..)/)`
    my_list: $ => seq('(', $._my_list_item, repeat(seq(',', $._my_list_item)), optional(','), ')'),
    _my_list_item: $ => choice('undef',
      seq(optional($.type), choice($.scalar_variable, $.array_variable, $.hash_variable))),

    _primary_expression: $ => choice(
      $.my_expression,
      $.number,
      $.string,
      $.q_string,
      $.qw_list,
      $.heredoc,
      $.regex_m,
      $.regex_qr,
      $.regex,
      $.substitution,
      $.transliteration,
      $.function_ref,
      $._sigil_variable,
      $.special_variable,
      $.anonymous_array,
      $.anonymous_hash,
      $.anonymous_function,
      $.do_block,
      $.diamond,
      $.parenthesized,
      $.fat_comma_pair,
      $.identifier,
      $.namespaced_identifier,
      'undef',
      '__PACKAGE__',
      '__FILE__',
      '__LINE__',
    ),

    parenthesized: $ => seq('(', optional($._expression_list), ')'),

    // $h{and}: a low-precedence word alone in a subscript is a key
    _word_key: $ => alias(choice('and', 'or', 'xor', 'not'), $.identifier),

    fat_comma_pair: $ => prec.right(PREC.ASSIGN, seq(
      // (and => 1, or => 2): a word in front of => is a key, not an operator
      field('key', choice($._expression, alias(choice('and', 'or', 'xor', 'not'), $.identifier))),
      '=>',
      field('value', $._expression),
    )),

    anonymous_array: $ => seq('[', optional($._expression_list), ']'),

    anonymous_hash: $ => prec(-1, seq(
      '{', optional($._expression_list), '}',
    )),

    anonymous_function: $ => seq(
      choice('func', 'fn'),
      optional($.parameter_list),
      optional($.type),
      $.block,
    ),

    do_block: $ => seq('do', $.block),

    diamond: $ => token(/<\$?[A-Za-z_][A-Za-z0-9_]*>/),

    heredoc: $ => $.heredoc_start,

    // --------------------------------------------------------- variables

    _sigil_variable: $ => choice(
      $.scalar_variable,
      $.array_variable,
      $.hash_variable,
      $.dereference,
    ),

    _any_variable: $ => choice(
      $.scalar_variable,
      $.array_variable,
      $.hash_variable,
    ),

    // $name, and a package's variable named from outside: $Pkg::name
    scalar_variable: $ => token(/\$[A-Za-z_][A-Za-z0-9_]*(::[A-Za-z_][A-Za-z0-9_]*)*|\$[0-9]+|\$_|\$&|\$!|\$#\$?[A-Za-z_][A-Za-z0-9_]*/),
    array_variable: $ => token(/@[A-Za-z_][A-Za-z0-9_]*(::[A-Za-z_][A-Za-z0-9_]*)*|@_/),
    hash_variable: $ => token(/%[A-Za-z_][A-Za-z0-9_]*(::[A-Za-z_][A-Za-z0-9_]*)*/),

    dereference: $ => prec(PREC.UNARY, choice(
      token(/\$\$[A-Za-z_][A-Za-z0-9_]*/),
      token(/@\$[A-Za-z_][A-Za-z0-9_]*/),
      token(/%\$[A-Za-z_][A-Za-z0-9_]*/),
      seq(token(/([$@%]|\$#)\{/), $._expression, '}'),
      seq(token(/\$\$\{/), $._expression, '}'),
    )),

    special_variable: $ => token(choice('STDIN', 'STDOUT', 'STDERR')),

    // ----------------------------------------------------------- lexical

    identifier: $ => /[A-Za-z_][A-Za-z0-9_]*/,

    namespaced_identifier: $ => /[A-Za-z_][A-Za-z0-9_]*(::[A-Za-z_][A-Za-z0-9_]*)+/,

    // Composed from the identifier/word token: a parallel regex token would
    // lose to word-token keyword extraction and never lex.
    package_name: $ => choice($.identifier, $.namespaced_identifier),

    function_name: $ => prec(1, choice($.identifier, $.namespaced_identifier)),

    // array<int>, hash<num>, hash<str, int>, array<Pkg::Class>
    type: $ => choice(
      seq(choice('array', 'hash'), optional($.type_arguments)),
      ...TYPES.filter(t => t !== 'array' && t !== 'hash'),
      $.identifier,
    ),

    type_arguments: $ => seq(
      '<',
      $._element_type,
      optional(seq(',', $._element_type)),
      '>',
    ),

    // nested: array<array<int>>, hash<str, array<Dog>>
    _element_type: $ => choice(
      'int', 'num', 'str', 'scalar',
      seq(choice('array', 'hash'), optional($.type_arguments)),
      $.package_name,
    ),

    number: $ => token(choice(
      /0[xX][0-9a-fA-F]+/,
      /\d+(\.\d+)?([eE][+-]?\d+)?/,
    )),

    // Every token INSIDE a string is immediate: extras (comments, POD,
    // heredoc bodies) must never fire between string-content tokens — a
    // '#' in string content would otherwise start a comment that swallows
    // the closing quote.
    // Content tokens carry prec 2 — above the comment tokens' prec — so a
    // literal "/*" or "#" inside a string can never lose the lexical race
    // to a comment extra (which would swallow the closing quote).
    string: $ => choice(
      seq(
        '"',
        repeat(choice(
          $.escape_sequence,
          $.interpolation,
          token.immediate(prec(2, /[^"\\$@]+/)),
          token.immediate(prec(2, /[$@]/)),
        )),
        token.immediate('"'),
      ),
      seq(
        "'",
        repeat(choice(
          token.immediate(prec(2, /\\./)),
          token.immediate(prec(2, /[^'\\]+/)),
        )),
        token.immediate("'"),
      ),
    ),

    escape_sequence: $ => token.immediate(/\\x\{[0-9a-fA-F_ ]*\}|\\o\{[0-7_ ]*\}|\\c[@-_a-z?]|\\x[0-9a-fA-F]{1,2}|\\[0-7]{1,3}|\\./),

    interpolation: $ => token.immediate(choice(
      /\$\{[A-Za-z_][A-Za-z0-9_]*\}/,
      /\$[A-Za-z_][A-Za-z0-9_]*(->(\{[^}]*\}|\[[^\]]*\]))*/,
      /@[A-Za-z_][A-Za-z0-9_]*/,
    )),

    // Paired delimiters support one nesting level (qq(a (b) c)), matching
    // Perl's balanced-delimiter behavior for the practical cases.
    q_string: $ => token(choice(
      seq(choice('q', 'qq'), /\s*\(/, /([^()\\]|\\.|\(([^()\\]|\\.)*\))*/, ')'),
      seq(choice('q', 'qq'), /\s*\{/, /([^{}\\]|\\.|\{([^{}\\]|\\.)*\})*/, '}'),
      seq(choice('q', 'qq'), /\s*\[/, /([^\[\]\\]|\\.|\[([^\[\]\\]|\\.)*\])*/, ']'),
      seq(choice('q', 'qq'), /\s*</, /([^<>\\]|\\.|<([^<>\\]|\\.)*>)*/, '>'),
      seq(choice('q', 'qq'), '/', /([^\/\\]|\\.)*/, '/'),
      seq(choice('q', 'qq'), '|', /([^|\\]|\\.)*/, '|'),
      seq(choice('q', 'qq'), '!', /([^!\\]|\\.)*/, '!'),
    )),

    qw_list: $ => token(choice(
      seq('qw', /\s*\(/, /[^)]*/, ')'),
      seq('qw', /\s*\[/, /[^\]]*/, ']'),
      seq('qw', /\s*\{/, /[^}]*/, '}'),
      seq('qw', /\s*</, /[^>]*/, '>'),
      seq('qw', '/', /[^\/]*/, '/'),
      seq('qw', '!', /[^!]*/, '!'),
      seq('qw', '|', /[^|]*/, '|'),
    )),

    function_ref: $ => token(/\\&[A-Za-z_][A-Za-z0-9_]*(::[A-Za-z_][A-Za-z0-9_]*)*/),

    regex_m: $ => token(choice(
      seq('m', '/', /([^\/\\\n]|\\.)*/, '/', /[gimsx]*/),
      seq('m', '{', /([^{}\\]|\\.)*/, '}', /[gimsx]*/),
      seq('m', '(', /([^()\\]|\\.)*/, ')', /[gimsx]*/),
      seq('m', '[', /([^\[\]\\]|\\.)*/, ']', /[gimsx]*/),
      seq('m', '!', /([^!\\\n]|\\.)*/, '!', /[gimsx]*/),
      seq('m', '|', /([^|\\\n]|\\.)*/, '|', /[gimsx]*/),
      seq('m', '#', /([^#\\\n]|\\.)*/, '#', /[gimsx]*/),
      seq('m', ',', /([^,\\\n]|\\.)*/, ',', /[gimsx]*/),
    )),

    // qr/pattern/flags: a regex object
    regex_qr: $ => token(choice(
      seq('qr', '/', /([^\/\\\n]|\\.)*/, '/', /[imsxn]*/),
      seq('qr', '{', /([^{}\\]|\\.)*/, '}', /[imsxn]*/),
      seq('qr', '(', /([^()\\]|\\.)*/, ')', /[imsxn]*/),
      seq('qr', '[', /([^\[\]\\]|\\.)*/, ']', /[imsxn]*/),
      seq('qr', '<', /([^<>\\]|\\.)*/, '>', /[imsxn]*/),
      seq('qr', '!', /([^!\\\n]|\\.)*/, '!', /[imsxn]*/),
      seq('qr', '|', /([^|\\\n]|\\.)*/, '|', /[imsxn]*/),
      seq('qr', '#', /([^#\\\n]|\\.)*/, '#', /[imsxn]*/),
    )),

    // First char excludes '*' so '/*' always lexes as a block comment.
    // split(//, $s)
    empty_regex: $ => '//',

    regex: $ => token(seq('/', /[^*\/\\\n]|\\./, /([^\/\\\n]|\\.)*/, '/', /[gimsx]*/)),

    substitution: $ => token(choice(
      seq('s', '/', /([^\/\\\n]|\\.)*/, '/', /([^\/\\\n]|\\.)*/, '/', /[gimsxe]*/),
      seq('s', '{', /([^{}\\]|\\.)*/, '}', /\s*\{/, /([^{}\\]|\\.)*/, '}', /[gimsxe]*/),
      seq('s', '(', /([^()\\]|\\.)*/, ')', /\s*\(/, /([^()\\]|\\.)*/, ')', /[gimsxe]*/),
      seq('s', '[', /([^\[\]\\]|\\.)*/, ']', /\s*\[/, /([^\[\]\\]|\\.)*/, ']', /[gimsxe]*/),
      seq('s', '!', /([^!\\\n]|\\.)*/, '!', /([^!\\\n]|\\.)*/, '!', /[gimsxe]*/),
      seq('s', '|', /([^|\\\n]|\\.)*/, '|', /([^|\\\n]|\\.)*/, '|', /[gimsxe]*/),
      seq('s', '#', /([^#\\\n]|\\.)*/, '#', /([^#\\\n]|\\.)*/, '#', /[gimsxe]*/),
      seq('s', ',', /([^,\\\n]|\\.)*/, ',', /([^,\\\n]|\\.)*/, ',', /[gimsxe]*/),
    )),

    transliteration: $ => token(choice(
      seq(choice('tr', 'y'), '/', /([^\/\\\n]|\\.)*/, '/', /([^\/\\\n]|\\.)*/, '/', /[cdsr]*/),
      seq(choice('tr', 'y'), '{', /([^{}\\]|\\.)*/, '}', /\s*\{/, /([^{}\\]|\\.)*/, '}', /[cdsr]*/),
      seq(choice('tr', 'y'), '(', /([^()\\]|\\.)*/, ')', /\s*\(/, /([^()\\]|\\.)*/, ')', /[cdsr]*/),
      seq(choice('tr', 'y'), '[', /([^\[\]\\]|\\.)*/, ']', /\s*\[/, /([^\[\]\\]|\\.)*/, ']', /[cdsr]*/),
      seq(choice('tr', 'y'), '!', /([^!\\\n]|\\.)*/, '!', /([^!\\\n]|\\.)*/, '!', /[cdsr]*/),
      seq(choice('tr', 'y'), '|', /([^|\\\n]|\\.)*/, '|', /([^|\\\n]|\\.)*/, '|', /[cdsr]*/),
      seq(choice('tr', 'y'), '#', /([^#\\\n]|\\.)*/, '#', /([^#\\\n]|\\.)*/, '#', /[cdsr]*/),
      seq(choice('tr', 'y'), ',', /([^,\\\n]|\\.)*/, ',', /([^,\\\n]|\\.)*/, ',', /[cdsr]*/),
    )),

    comment: $ => token(/#.*/),

    block_comment: $ => token(prec(1, seq('/*', /[^*]*\*+([^/*][^*]*\*+)*/, '/'))),
  },
});

function sepBy1(sep, rule) {
  return seq(rule, repeat(seq(sep, rule)));
}

function sepBy(sep, rule) {
  return sepBy1(sep, rule);
}
