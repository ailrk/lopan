<?php
require_once "u.php";
function area($n) { return twice($n) + inner($n) + dup($n); }
function shadow($twice) { return $twice + 1; }
