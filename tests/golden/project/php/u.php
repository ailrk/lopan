<?php
function twice($x) { return $x * 2; }
function outer($x) {
    $inner = function ($y) { return $y; };
    return $inner($x);
}
