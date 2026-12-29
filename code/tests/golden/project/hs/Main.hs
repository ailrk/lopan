module Main where

import U

area :: Int -> Int
area n = twice n + inner n + secret n + dup n

shadow :: Int -> Int
shadow twice = twice + 1
