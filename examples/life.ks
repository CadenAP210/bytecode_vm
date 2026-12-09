# Conway's Game of Life on a small wrapping board: a glider crossing it.
let W = 20
let H = 10

fn make_board() {
  let rows = []
  for y in 0..H {
    let row = []
    for x in 0..W { push(row, false) }
    push(rows, row)
  }
  return rows
}

fn show(board, gen) {
  print("generation " + str(gen))
  for row in board {
    let line = []
    for cell in row { push(line, cell and "#" or ".") }
    print(join(line))
  }
}

fn step(board) {
  let next = make_board()
  for y in 0..H {
    for x in 0..W {
      let n = 0
      for dy in -1..2 {
        for dx in -1..2 {
          if (dx != 0 or dy != 0) and board[(y + dy) % H][(x + dx) % W] { n += 1 }
        }
      }
      next[y][x] = n == 3 or (n == 2 and board[y][x])
    }
  }
  return next
}

let board = make_board()
for p in [[1, 0], [2, 1], [0, 2], [1, 2], [2, 2]] { board[p[1]][p[0]] = true }
for gen in 0..9 {
  if gen % 4 == 0 { show(board, gen) }
  board = step(board)
}
