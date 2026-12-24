#!/usr/bin/env perl
# Drives strada-lsp over pipes for t/tools_test/run.sh: sends the requests
# below and prints one condensed line per answer.
#   lsp_client.pl SERVER WORKDIR
use strict; use warnings;
use IPC::Open2; use JSON::PP;
my ($server, $dir) = @ARGV;
my $pid = open2(my $out, my $in, $server);
binmode($in); binmode($out); binmode(STDOUT, ":utf8");
my $next = 1;
sub put { my ($m) = @_; my $j = encode_json($m); print $in "Content-Length: " . length($j) . "\r\n\r\n$j"; $in->flush(); }
sub get {
    my $len = 0;
    while (defined(my $l = <$out>)) { $l =~ s/\r?\n$//; last if $l eq ""; $len = $1 if $l =~ /^Content-Length:\s*(\d+)/i; }
    return undef unless $len;
    my $buf = ""; read($out, $buf, $len) == $len or return undef;
    return decode_json($buf);
}
my @notes;
sub request { my ($method, $params) = @_; my $id = $next++; put({ jsonrpc => "2.0", id => $id, method => $method, params => $params });
    while (defined(my $m = get())) { if (exists $m->{id} && $m->{id} == $id) { return $m; } push @notes, $m; } die "no answer to $method\n"; }
sub notify { my ($method, $params) = @_; put({ jsonrpc => "2.0", method => $method, params => $params }); }
sub diag { my ($uri) = @_; while (1) { for my $i (0..$#notes) { my $n = $notes[$i]; if ($n->{method} eq "textDocument/publishDiagnostics" && $n->{params}{uri} eq $uri) { splice(@notes, $i, 1); return $n->{params}{diagnostics}; } } my $m = get() // die "no diagnostics\n"; push @notes, $m; } }
sub short { my ($u) = @_; $u =~ s{^file://\Q$dir\E/}{}; return $u; }

my $uri = "file://$dir/app.strada";
my $text = do { local $/; open(my $f, "<", "$dir/app.strada") or die; <$f> };
my $r = request("initialize", { processId => undef, rootUri => "file://$dir", capabilities => {} });
my $caps = $r->{result}{capabilities};
print "capabilities: ", join(" ", map { $_ . "=" . (ref($caps->{$_}) ? "obj" : $caps->{$_} ? 1 : 0) } sort keys %$caps), "\n";
notify("initialized", {});
notify("textDocument/didOpen", { textDocument => { uri => $uri, languageId => "strada", version => 1, text => $text } });
for my $d (@{ diag($uri) }) { print "diagnostic: ", $d->{range}{start}{line} + 1, ":", $d->{range}{start}{character} + 1, " sev ", $d->{severity}, " [", $d->{code}, "] ", $d->{message}, "\n"; }
$r = request("textDocument/documentSymbol", { textDocument => { uri => $uri } });
print "symbol: ", join(" | ", map { "$_->{name}($_->{kind})\@" . ($_->{range}{start}{line} + 1) } @{ $r->{result} }), "\n";
my @lines = split(/\n/, $text);
sub pos_of { my ($needle, $nth) = @_; $nth //= 1; for my $i (0..$#lines) { my $from = 0; while ((my $c = index($lines[$i], $needle, $from)) >= 0) { return { line => $i, character => $c + 1 } if --$nth == 0; $from = $c + 1; } } die "no $needle\n"; }
for my $case (["greet(", 2, "local call"], ["Shapes::area", 1, "module function"], ["Shapes::Circle::new", 1, "nested package"], ["helper(", 2, "method call"], ["nothing_here", 1, "unknown"]) {
    $r = request("textDocument/definition", { textDocument => { uri => $uri }, position => pos_of($case->[0], $case->[1]) });
    print "definition ($case->[2]): ", ($r->{result} ? short($r->{result}{uri}) . ":" . ($r->{result}{range}{start}{line} + 1) . ":" . ($r->{result}{range}{start}{character} + 1) : "none"), "\n";
}
for my $case (["greet(", 2, "function"], ["Shapes::area", 1, "module function"], ["core::getpid", 1, "builtin"], ["nothing_here", 1, "unknown"]) {
    $r = request("textDocument/hover", { textDocument => { uri => $uri }, position => pos_of($case->[0], $case->[1]) });
    my $v = $r->{result} ? $r->{result}{contents}{value} : "none"; $v =~ s/\n+/ ~ /g;
    print "hover ($case->[2]): $v\n";
}
$r = request("textDocument/completion", { textDocument => { uri => $uri }, position => { line => 5, character => 4 } });
my %labels = map { $_->{label} => $_ } @{ $r->{result}{items} };
print "completion: ", join(" ", map { $_ . "=" . (exists $labels{$_} ? 1 : 0) } ("greet", "helper", "\$name", "\@list", "foreach", "core::getpid", "zzz_none")), " many=", (scalar(keys %labels) > 100 ? 1 : 0), "\n";
$r = request("textDocument/formatting", { textDocument => { uri => $uri }, options => { tabSize => 4, insertSpaces => JSON::PP::true } });
my $edits = $r->{result}; print "formatting: ", scalar(@$edits), " edit(s)\n";
if (@$edits) { my $new = $edits->[0]{newText}; my @nl = split(/\n/, $new); print "  formatted line 21: [$nl[20]]\n  formatted line 22: [$nl[21]]\n"; }
# an edit: the buffer now has a mistake the linter knows
(my $changed = $text) =~ s/say\(greet\(\$name\)\);/say("hello \$name");/;
notify("textDocument/didChange", { textDocument => { uri => $uri, version => 2 }, contentChanges => [{ text => $changed }] });
print "after edit: ", join("; ", map { ($_->{range}{start}{line} + 1) . " [" . $_->{code} . "]" } @{ diag($uri) }), "\n";
$r = request("textDocument/rename", { textDocument => { uri => $uri }, position => { line => 0, character => 0 }, newName => "x" });
print "unsupported: ", ($r->{error} ? $r->{error}{code} : "answered"), "\n";
notify("textDocument/didClose", { textDocument => { uri => $uri } });
print "after close: ", scalar(@{ diag($uri) }), " diagnostics\n";
$r = request("shutdown", undef);
print "shutdown: ", (exists $r->{result} && !defined $r->{result} ? "null" : "other"), "\n";
notify("exit", undef);
waitpid($pid, 0);
print "exit status: ", $? >> 8, "\n";
