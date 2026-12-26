# Forma templates

`lib/Forma.strada` renders text templates with `{{tags}}`. It is one of the two
template engines in the library; the other, `Template`, uses Template Toolkit
syntax (see [TEMPLATE_TOOLKIT.md](TEMPLATE_TOOLKIT.md)).

```strada
use lib "lib";
use Forma;

func main() int {
    Forma::init("./templates");
    my scalar $vars = {title => "Users", users => [{name => "Al"}, {name => "Bo"}]};
    print(Forma::render_safe("users.html", $vars));
    return 0;
}
```

```html
<h1>{{title}}</h1>
{{#each users}}
  <p>{{@number}}. {{name}}</p>
{{else}}
  <p>Nobody.</p>
{{/each}}
```

For HTML use `render_safe` / `render_string_safe`, which escape every value for
the place it stands in. `render` / `render_string` escape nothing.

## Values

| Tag | Value |
|---|---|
| `{{name}}`, `{{user.address.city}}` | variable, fields |
| `{{items.0}}`, `{{items[0]}}`, `{{items[-1]}}`, `{{items[@index]}}` | array element |
| `{{prices["unit price"]}}`, `{{prices[key]}}` | hash value; the second key comes from a variable |
| `{{items.length}}` | number of elements, hash keys, or characters |
| `{{this}}`, `{{.}}` | current item |
| `{{../name}}`, `{{../../name}}` | the scope around the loop or partial |
| `{{@root.name}}` | the variables the outermost template was given |

A variable that does not exist is empty. Everything else that is wrong is an
error (see [Errors](#errors)).

## Conditions

```
{{#if user.admin && !user.locked}} ...
{{else if count > limit || role == "owner"}} ...
{{elsif (contains tags "new")}} ...
{{else}} ...
{{/if}}
{{#unless items}} ... {{/unless}}
```

- Operators, loosest first: `||` (`or`), `&&` (`and`), `!` (`not`), then
  `== != < > <= >=`. Parentheses group and hold helper calls.
- `==` and `!=` compare numbers when both sides are numbers, otherwise text.
  The others compare numbers when either side is a number.
- Text needs quotes: `role == owner` compares with a variable named `owner`.
- Undefined, `""`, `0` and an empty array are false. An empty hash is true.

`{{#if_eq a b}}`, `if_ne`, `if_gt`, `if_lt`, `if_ge`, `if_le` compare two values
and also take `{{else}}` and `{{else if ...}}`. Here a bare word that is no
variable stands for itself: `{{#if_eq status active}}`.

```
{{#switch role}}
  {{#case "admin" "owner"}} ... {{/case}}
  {{#default}} ... {{/default}}
{{/switch}}
```

## Loops

```
{{#each users}}{{name}}{{else}}none{{/each}}
{{#each user in users}}{{user.name}}{{/each}}
{{#each key, value in settings}}{{key}}={{value}}{{/each}}
{{#range 1 pages}}{{.}}{{/range}}
```

`each` takes an array or a hash, a hash in the order its keys were added. Without a loop name,
the fields of an item that is a hash are variables in the body.

| Name | |
|---|---|
| `@index`, `@number` | position from 0, from 1 |
| `@key` | hash key (array: index) |
| `@first`, `@last`, `@even`, `@odd` | 1 or 0 |

## Scopes

`{{#with user}}{{name}}{{else}}...{{/with}}` makes the fields of an object
variables. `{{#set total = (add total price)}}` assigns a variable, also in the
scopes around the loop or `with` it stands in:

```
{{#set total = 0}}{{#each items}}{{#set total = (add total price)}}{{/each}}{{total}}
```

A `set` inside a partial stays there, and one that names a loop's variable or a
field of its item stays in that iteration. At the outermost level it changes
the hash the program passed in.

## Partials and layouts

```
{{> card.html}}
{{> card.html title="Hello" size=(add n 1)}}
{{> card.html user}}            the fields of user become variables
{{> (lookup layouts kind)}}     the name comes from an expression
```

`Forma::render_with_layout("page.html", "layout.html", $vars)` renders the page,
then the layout with the page in `content`. In a layout rendered with
`render_safe`, write `{{{content}}}`.

Partials may include themselves (trees); more than 50 levels is an error.

## Helpers and filters

`{{upper name}}`, `{{name | upper}}` and `{{truncate (upper name) 10}}` all work:
every built-in helper is a filter whose first argument is the piped value.
`name(a, b)` is another way to write a call.

| Kind | Helpers |
|---|---|
| Text | `upper` `lower` `capitalize` `trim` `reverse` `strip_tags` `nl2br`, `truncate S N ["..."]`, `replace S FIND WITH`, `contains S X`, `starts_with S X`, `ends_with S X`, `pad_left S N [CHAR]`, `pad_right S N [CHAR]`, `repeat S N`, `plural N ONE MANY` |
| Lists | `length` `first` `last` `reverse`, `join LIST SEP`, `contains LIST X`, `lookup OBJECT KEY ...` |
| Numbers | `add` `subtract` `multiply` `divide` `mod`, `round N PLACES`, `format_number N PLACES`, `commas`, `money`, `currency N CODE`, `percent N PLACES` |
| Dates | `date_format WHEN FORMAT`, `time_ago WHEN` |
| Choice | `default V OTHER`, `iif CONDITION YES NO` |
| Output | `json` `dump` `raw` `escape` (`h`) `js` `css` `safe_url` `url_encode` `url_decode` |

`date_format` takes a Unix time, `"now"`, or a date such as
`2026-12-26 09:30:00` (local time). The format is strftime's (`"%Y-%m-%d"`), or
made of `YYYY YY MMMM MMM MM M DD D dddd ddd HH H hh h mm m ss s A a`. Other
words are text, and so is anything in brackets: `"D MMMM [at] HH:mm"`.

### Your own

```strada
func initials(scalar $args, scalar $vars) str {
    return join("", map { substr($_, 0, 1); } split(" ", $args->[0]));
}
Forma::register_helper("initials", \&initials);     # {{initials name}}, {{name | initials}}

func panel(scalar $args, scalar $vars, scalar $block) str {
    return "<section>" . $block->render($block->scope({title => $args->[0]})) . "</section>";
}
Forma::register_block_helper("panel", \&panel);     # {{#panel "News"}}<h2>{{title}}</h2>{{/panel}}
```

A helper gets its argument values (`undef` for a variable that does not exist);
in safe mode its result is escaped like any value. A block helper also gets the
block: `render([$vars])` is the body, `inverse([$vars])` the part after
`{{else}}`, `scope({...})` the surrounding variables with some added. Its result
is written as it is. Your helpers replace built-in ones of the same name.

`{{#name}}...{{/name}}` without a block helper of that name is a section over a
variable: a list repeats the block, an object is opened, anything else is a
condition.

## White space, comments, literal braces

```
{{~name~}}                      removes the white space on that side
{{! comment }}  {{!-- comment with {{tags}} --}}
\{{name}}                       the text {{name}}
{{#raw}} {{left alone}} {{/raw}}     also {{{{raw}}}} ... {{{{/raw}}}}
```

## Safe mode

| Place of the tag | What is written |
|---|---|
| Text, comments, ordinary attributes | `& < > " '` as entities; in an attribute without quotes, white space, `=` and `` ` `` too |
| Start of a URL attribute (`href`, `src`, `action`, ...) | the same, but `#` for a URL that is not relative, `http`, `https`, `mailto`, `tel`, `sms`, `ftp` or a bitmap `data:image` |
| `<script>`, `onclick=` and other handlers | a JavaScript value: text in quotes, numbers, lists and hashes as JSON, `null` for undef |
| Inside a string of that JavaScript | text escaped for the string |
| `<style>`, `style=` | CSS escapes for all but plain words, numbers, colours and `rgb()`-like calls |
| Between attributes | plain attribute names |

So `<script>var user = {{user}}; say('{{name}}');</script>` is right as it stands.

`{{{html}}}` and `{{html | raw}}` write a value unchanged wherever they stand.
`escape`, `js`, `css` and `safe_url` do one of the above by hand, for templates
rendered without safe mode; `Forma::escape_html`, `escape_js`, `escape_css` and
`safe_url` are the same functions for Strada code.

The branches of a block have to end in the same place.
`<a {{#if x}}title="{{/if}}>` is an error in safe mode, because what follows
would be inside a value in one case only.

## Errors

An error is thrown as text with the template and line:

```
Forma: page.html line 12: unknown helper 'uper' in {{uper name}}
Forma: page.html line 30: {{/each}} does not match {{#if}} opened at page.html line 21
```

Thrown for: an unknown helper, filter or block; too few arguments; an expression
that does not parse; a missing template, partial or layout; blocks, tags and
comments that are not closed, closed wrongly or closed without being open;
a second or misplaced `{{else}}`; text between the cases of a `switch`.
Mistakes in the structure are found when the template is first read; unknown
helpers and partials when the tag runs.

## Templates inside the program

Templates are files, read when the program runs. `strada-forma` can put them
into the program instead, so that there is one file to install and no template
can be missing:

```sh
strada-forma templates -o lib/Pages.strada
strada -DBUILTIN_PAGES app.strada
```

```strada
use Forma;
#ifdef BUILTIN_PAGES
use Pages;
#endif
```

Without `-DBUILTIN_PAGES` the same program reads the directory, so while you
work on the templates a change needs no compiling. Nothing else in the program
differs: `render("page.html", ...)`, partials and layouts look in the program
first and then in the directory.

`strada-forma` first checks every template: a block that is not closed, a
broken expression or a partial that does not exist stops the build. Unknown
helpers are found when the tag runs, because your own are registered then.
`strada-forma --check templates` only checks.

In a Makefile:

```make
lib/Pages.strada: $(wildcard templates/*)
	strada-forma templates -o $@
```

The templates are stored as text and parsed at their first use, like files.
Anyone who has the program can read them.

## Functions

| Function | |
|---|---|
| `init($dir)`, `set_dir($dir)`, `get_dir()` | template directory |
| `render($name, $vars)`, `render_safe($name, $vars)` | render a file |
| `render_string($text, $vars)`, `render_string_safe($text, $vars)` | render a string |
| `render_with_layout($name, $layout, $vars)`, `include($name, $vars)`, `load($name)` | |
| `compile($text)`, `execute($nodes, $vars)` | parse once, run often (not safe mode) |
| `set_cache(0 or 1)`, `clear_cache()` | templates are read once by default |
| `add_template($name, $text)`, `has_template($name)` | a template without a file |
| `check($text, $name)` | parse only: throws for a mistake, returns the partials it names |
| `register_helper`, `unregister_helper`, `has_helper`, `list_helpers` | |
| `register_block_helper`, `unregister_block_helper`, `has_block_helper`, `clear_helpers` | |
| `get_var($path, $vars)`, `resolve_value($expression, $vars)` | what a tag would see |
