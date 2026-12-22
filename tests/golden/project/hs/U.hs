module U (twice, outer) where

twice :: Int -> Int
twice x = x * 2

outer :: Int -> Int
outer x = inner x
  where
    inner y = y

secret :: Int -> Int
secret x = x
