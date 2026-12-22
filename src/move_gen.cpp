#include "move_gen.h"

#include "attacks.h"
#include "make.h"

#include <cstdlib>

namespace SHAYVERI {

static void push_moves_from_mask(MoveList &out, Square from, U64 mask) {
    while (mask) {
        Square to = __builtin_ctzll(mask);
        mask &= mask - 1;
        out.add(create_move(from, to));
    }
}

static void add_promotions(MoveList &moves, Square from, Square to) {
    moves.add(create_move(from, to, QUEEN));
    moves.add(create_move(from, to, ROOK));
    moves.add(create_move(from, to, BISHOP));
    moves.add(create_move(from, to, KNIGHT));
}

template<Colour Side, bool CapturesOnly>
static void generate_pawn_moves(const Board &b, MoveList &moves, U64 enemy) {
    constexpr Piece pawn = Side == WHITE ? WP : BP;
    constexpr int push = Side == WHITE ? 8 : -8;
    constexpr Rank start_rank = Side == WHITE ? RANK_2 : RANK_7;
    constexpr Rank promotion_rank = Side == WHITE ? RANK_7 : RANK_2;

    U64 pawns = b.bit_boards[pawn];
    while (pawns) {
        const Square from = pop_lsb(pawns);
        const Rank rank = get_rank(from);
        const Square forward = from + push;

        if constexpr (!CapturesOnly) {
            if (is_valid(forward) && !(b.occupied & bb_square(forward))) {
                if (rank == promotion_rank) {
                    add_promotions(moves, from, forward);
                } else {
                    moves.add(create_move(from, forward));
                    const Square double_push = forward + push;
                    if (rank == start_rank && !(b.occupied & bb_square(double_push)))
                        moves.add(create_move(from, double_push));
                }
            }
        } else if (rank == promotion_rank && !(b.occupied & bb_square(forward))) {
            add_promotions(moves, from, forward);
        }

        U64 captures = pawn_attacks(Side, from) & enemy;
        while (captures) {
            const Square to = pop_lsb(captures);
            if (rank == promotion_rank) add_promotions(moves, from, to);
            else moves.add(create_move(from, to));
        }

        if (b.en_passant != SQ_NONE &&
            (pawn_attacks(Side, from) & bb_square(b.en_passant)))
            moves.add(create_ep_move(from, b.en_passant));
    }
}

template<Colour Side>
static void generate_piece_moves(const Board &b, MoveList &moves, U64 targets) {
    constexpr Piece knight = Side == WHITE ? WN : BN;
    constexpr Piece bishop = Side == WHITE ? WB : BB;
    constexpr Piece rook = Side == WHITE ? WR : BR;
    constexpr Piece queen = Side == WHITE ? WQ : BQ;

    U64 pieces = b.bit_boards[knight];
    while (pieces) {
        const Square from = pop_lsb(pieces);
        push_moves_from_mask(moves, from, knight_attacks(from) & targets);
    }
    pieces = b.bit_boards[bishop];
    while (pieces) {
        const Square from = pop_lsb(pieces);
        push_moves_from_mask(moves, from, bishop_attacks(from, b.occupied) & targets);
    }
    pieces = b.bit_boards[rook];
    while (pieces) {
        const Square from = pop_lsb(pieces);
        push_moves_from_mask(moves, from, rook_attacks(from, b.occupied) & targets);
    }
    pieces = b.bit_boards[queen];
    while (pieces) {
        const Square from = pop_lsb(pieces);
        push_moves_from_mask(moves, from, queen_attacks(from, b.occupied) & targets);
    }

    const Square king = king_square(b, Side);
    push_moves_from_mask(moves, king, king_attacks(king) & targets);
}

template<Colour Side>
static void generate_castling_moves(const Board &b, MoveList &moves) {
    constexpr Rank rank = Side == WHITE ? RANK_1 : RANK_8;
    constexpr Piece rook = Side == WHITE ? WR : BR;
    constexpr int kingside_right = Side == WHITE ? WHITE_KINGSIDE : BLACK_KINGSIDE;
    constexpr int queenside_right = Side == WHITE ? WHITE_QUEENSIDE : BLACK_QUEENSIDE;
    constexpr Square king_from = make_square(FILE_E, rank);
    constexpr Square kingside_to = make_square(FILE_G, rank);
    constexpr Square queenside_to = make_square(FILE_C, rank);
    constexpr Square kingside_rook = make_square(FILE_H, rank);
    constexpr Square queenside_rook = make_square(FILE_A, rank);
    constexpr U64 kingside_empty = bb_square(make_square(FILE_F, rank)) |
        bb_square(kingside_to);
    constexpr U64 queenside_empty = bb_square(make_square(FILE_B, rank)) |
        bb_square(queenside_to) | bb_square(make_square(FILE_D, rank));
    constexpr Colour enemy = Side == WHITE ? BLACK : WHITE;

    if ((b.castling & kingside_right) && !(b.occupied & kingside_empty) &&
        b.get_piece(kingside_rook) == rook &&
        !is_square_attacked(b, king_from, enemy) &&
        !is_square_attacked(b, make_square(FILE_F, rank), enemy) &&
        !is_square_attacked(b, kingside_to, enemy))
        moves.add(create_move(king_from, kingside_to));

    if ((b.castling & queenside_right) && !(b.occupied & queenside_empty) &&
        b.get_piece(queenside_rook) == rook &&
        !is_square_attacked(b, king_from, enemy) &&
        !is_square_attacked(b, make_square(FILE_D, rank), enemy) &&
        !is_square_attacked(b, queenside_to, enemy))
        moves.add(create_move(king_from, queenside_to));
}

static bool attacked_with_occupancy(
    const Board &b, Square square, U64 attacker_occupied, U64 occupied) {
    return (attackers_to(b, square, occupied)
            & attacker_occupied) != 0;
}

struct LegalContext {
    Square king        = SQ_NONE;
    U64 enemy_occupied = 0;
    U64 checkers       = 0;
    U64 evasion_mask   = ~0ULL;
    U64 pinned         = 0;
    int check_count    = 0;
};

static LegalContext make_legal_context(const Board &b) {
    LegalContext context;
    const Colour side = b.side_to_move;
    const Colour enemy = flip(side);
    context.king = king_square(b, side);
    context.enemy_occupied =
        b.occupancies[static_cast<int>(enemy)];
    context.checkers =
        attackers_to(b, context.king, b.occupied)
        & context.enemy_occupied;
    context.check_count = __builtin_popcountll(context.checkers);
    if (context.check_count == 1) {
        const Square checker = __builtin_ctzll(context.checkers);
        context.evasion_mask =
            bb_square(checker) | squares_between(context.king, checker);
    } else if (context.check_count > 1) {
        context.evasion_mask = 0;
    }

    const U64 own = b.occupancies[static_cast<int>(side)];
    const U64 enemy_rook_sliders =
        side == WHITE
            ? (b.bit_boards[BR] | b.bit_boards[BQ])
            : (b.bit_boards[WR] | b.bit_boards[WQ]);
    const U64 enemy_bishop_sliders =
        side == WHITE
            ? (b.bit_boards[BB] | b.bit_boards[BQ])
            : (b.bit_boards[WB] | b.bit_boards[WQ]);
    U64 snipers =
        (rook_attacks(context.king, b.occupied ^ own)
             & enemy_rook_sliders)
        | (bishop_attacks(context.king, b.occupied ^ own)
             & enemy_bishop_sliders);
    while (snipers) {
        const Square sniper = pop_lsb(snipers);
        const U64 between = squares_between(context.king, sniper);
        const U64 blockers = between & own;
        if (__builtin_popcountll(blockers) == 1) context.pinned |= blockers;
    }
    return context;
}

static bool is_directly_legal(
    const Board &b, Move move, const LegalContext &context) {
    const Colour side = b.side_to_move;
    const Square from = move_from(move);
    const Square to = move_to(move);
    const Piece moved = b.get_piece(from);
    const bool king_move = get_type(moved) == KING;
    if (!king_move && context.check_count == 0 && !is_ep_move(move)
        && !(context.pinned & bb_square(from)))
        return true;

    U64 enemy_occupied = context.enemy_occupied;

    U64 occupied = b.occupied & ~bb_square(from);
    if (is_ep_move(move)) {
        const Square captured_square = side == WHITE ? to - 8 : to + 8;
        occupied &= ~bb_square(captured_square);
        enemy_occupied &= ~bb_square(captured_square);
    } else {
        occupied &= ~bb_square(to);
        enemy_occupied &= ~bb_square(to);
    }
    occupied |= bb_square(to);

    if (king_move) {
        const bool castling =
            std::abs(static_cast<int>(get_file(from))
                     - static_cast<int>(get_file(to))) == 2;
        if (castling) {
            const CastleInfo castle =
                castle_info(side, to > from);
            occupied &= ~bb_square(castle.rook_from);
            occupied |= bb_square(castle.rook_to);
            const Square transit =
                from + (to > from ? 1 : -1);
            const U64 transit_occupied =
                (b.occupied & ~bb_square(from)) | bb_square(transit);
            if (attacked_with_occupancy(
                    b, transit, enemy_occupied, transit_occupied))
                return false;
        }
        return !attacked_with_occupancy(
            b, to, enemy_occupied, occupied);
    }

    if (context.check_count > 1) return false;

    const Square captured_square = is_ep_move(move)
        ? (side == WHITE ? to - 8 : to + 8)
        : to;
    if (context.check_count == 1
        && !(context.evasion_mask & bb_square(to))
        && !(context.checkers & bb_square(captured_square)))
        return false;

    // A pinned piece may only slide between its king and the pinning piece.
    if ((context.pinned & bb_square(from))
        && !(squares_between(context.king, to) & bb_square(from))
        && !(squares_between(context.king, from) & bb_square(to)))
        return false;

    // En passant removes a pawn from a square other than the destination and
    // can expose a horizontal, vertical, or diagonal attack on the king.
    if (is_ep_move(move))
        return !attacked_with_occupancy(
            b, context.king, enemy_occupied, occupied);

    return true;
}

static void keep_legal_moves(const Board &b, MoveList &moves) {
    const LegalContext context = make_legal_context(b);
    int kept = 0;
    for (int i = 0; i < moves.count; ++i) {
        const Move move = moves.moves[i];
        if (is_directly_legal(b, move, context)) moves.moves[kept++] = move;
    }
    moves.count = kept;
}

template<Colour Side>
static bool is_pseudo_legal_pawn_move(const Board &b, Move move) {
    constexpr int push = Side == WHITE ? 8 : -8;
    constexpr Rank start_rank = Side == WHITE ? RANK_2 : RANK_7;
    constexpr Rank promotion_rank = Side == WHITE ? RANK_7 : RANK_2;
    const Square from = move_from(move);
    const Square to = move_to(move);
    const PieceType promotion = move_promo(move);
    const U64 captures = pawn_attacks(Side, from);

    if (is_ep_move(move))
        return promotion == NONE_PTYPE && to == b.en_passant
            && (captures & bb_square(to));

    const bool promotes = promotion >= KNIGHT && promotion <= QUEEN;
    if (get_rank(from) == promotion_rank ? !promotes : promotion != NONE_PTYPE)
        return false;
    if (captures & b.occupancies[flip(Side)] & bb_square(to)) return true;
    if (b.occupied & bb_square(to)) return false;
    if (to == from + push) return true;
    return get_rank(from) == start_rank && to == from + 2 * push
        && !(b.occupied & bb_square(from + push));
}

static bool is_pseudo_legal(const Board &b, Move move) {
    const Square from = move_from(move);
    const Square to = move_to(move);
    const Piece moved = b.mailbox[from];
    const Colour side = b.side_to_move;
    if ((move >> 17) != 0 || moved == NONE_PIECE || get_colour(moved) != side
        || (b.occupancies[side] & bb_square(to)))
        return false;

    const PieceType type = get_type(moved);
    if (type == PAWN)
        return side == WHITE ? is_pseudo_legal_pawn_move<WHITE>(b, move)
                             : is_pseudo_legal_pawn_move<BLACK>(b, move);
    if (move_promo(move) != NONE_PTYPE || is_ep_move(move)) return false;

    switch (type) {
        case KNIGHT: return (knight_attacks(from) & bb_square(to)) != 0;
        case BISHOP: return (bishop_attacks(from, b.occupied) & bb_square(to)) != 0;
        case ROOK:   return (rook_attacks(from, b.occupied) & bb_square(to)) != 0;
        case QUEEN:  return (queen_attacks(from, b.occupied) & bb_square(to)) != 0;
        default: break;
    }
    if (king_attacks(from) & bb_square(to)) return true;
    if (std::abs(from - to) != 2) return false;
    MoveList castles;
    if (side == WHITE) generate_castling_moves<WHITE>(b, castles);
    else generate_castling_moves<BLACK>(b, castles);
    for (int i = 0; i < castles.count; ++i)
        if (castles.moves[i] == move) return true;
    return false;
}

MoveList generate_pseudo_legal_moves(Board &b) {
    MoveList moves;

    Colour curr = b.side_to_move;
    if (curr != WHITE && curr != BLACK) return moves;

    const int curr_idx = (curr == WHITE) ? 0 : 1;
    const int other_idx = curr_idx ^ 1;
    U64 curr_occupied = b.occupancies[curr_idx];
    U64 other_occupied = b.occupancies[other_idx];

    if (curr == WHITE) generate_pawn_moves<WHITE, false>(b, moves, other_occupied);
    else generate_pawn_moves<BLACK, false>(b, moves, other_occupied);

    if (curr == WHITE) generate_piece_moves<WHITE>(b, moves, ~curr_occupied);
    else generate_piece_moves<BLACK>(b, moves, ~curr_occupied);

    if (curr == WHITE) generate_castling_moves<WHITE>(b, moves);
    else generate_castling_moves<BLACK>(b, moves);

    return moves;
}

// Generates pseudo-legal captures and promotions only (used by qsearch when not in check).
MoveList generate_pseudo_legal_captures(Board &b) {
    MoveList moves;
    Colour curr = b.side_to_move;
    if (curr != WHITE && curr != BLACK) return moves;

    const int other_idx = (curr == WHITE) ? 1 : 0;
    U64 other_occupied = b.occupancies[other_idx];

    if (curr == WHITE) generate_pawn_moves<WHITE, true>(b, moves, other_occupied);
    else generate_pawn_moves<BLACK, true>(b, moves, other_occupied);

    if (curr == WHITE) generate_piece_moves<WHITE>(b, moves, other_occupied);
    else generate_piece_moves<BLACK>(b, moves, other_occupied);

    return moves;
}

MoveList generate_legal_moves(Board &b) {
    MoveList moves = generate_pseudo_legal_moves(b);
    keep_legal_moves(b, moves);
    return moves;
}

MoveList generate_legal_captures(Board &b) {
    MoveList moves = generate_pseudo_legal_captures(b);
    keep_legal_moves(b, moves);
    return moves;
}

MoveList generate_legal_moves_checked(Board &b) {
    const MoveList pseudo = generate_pseudo_legal_moves(b);
    MoveList legal;
    for (int i = 0; i < pseudo.count; ++i) {
        const Move move = pseudo.moves[i];
        Undo u;
        if (!make_generated_move(b, move, u)) continue;
        legal.add(move);
        unmake_move(b, move, u);
    }
    return legal;
}

Move find_first_legal_move(Board &b) {
    const MoveList legal = generate_legal_moves(b);
    return legal.count > 0 ? legal.moves[0] : MOVE_NONE;
}

bool is_legal_move(const Board &b, Move move) {
    return is_pseudo_legal(b, move)
        && is_directly_legal(b, move, make_legal_context(b));
}

bool gives_check(const Board &b, Move move) {
    const Colour side = b.side_to_move;
    const Square from = move_from(move);
    const Square to = move_to(move);
    const Square king = king_square(b, flip(side));
    const PieceType moved = get_type(b.mailbox[from]);
    const PieceType placed =
        move_promo(move) != NONE_PTYPE ? move_promo(move) : moved;
    const int own = side == WHITE ? 0 : 6;
    const U64 queens = b.bit_boards[own + WQ];
    U64 diagonal = (b.bit_boards[own + WB] | queens) & ~bb_square(from);
    U64 straight = (b.bit_boards[own + WR] | queens) & ~bb_square(from);
    U64 occupied = (b.occupied & ~bb_square(from)) | bb_square(to);

    switch (placed) {
        case PAWN:
            if (pawn_attacks(side, to) & bb_square(king)) return true;
            break;
        case KNIGHT:
            if (knight_attacks(to) & bb_square(king)) return true;
            break;
        case BISHOP: diagonal |= bb_square(to); break;
        case ROOK:   straight |= bb_square(to); break;
        case QUEEN:
            diagonal |= bb_square(to);
            straight |= bb_square(to);
            break;
        default:
            if (moved == KING && std::abs(from - to) == 2) {
                const CastleInfo castle = castle_info(side, to > from);
                occupied ^= bb_square(castle.rook_from) | bb_square(castle.rook_to);
                straight ^= bb_square(castle.rook_from) | bb_square(castle.rook_to);
            }
            break;
    }
    if (is_ep_move(move))
        occupied &= ~bb_square(side == WHITE ? to - 8 : to + 8);

    return (bishop_attacks(king, occupied) & diagonal)
        || (rook_attacks(king, occupied) & straight);
}

} // namespace SHAYVERI
