#pragma once

// Eigen's products on one thread, as the C++ replication builds them, even where the compiler is given OpenMP.
#ifndef EIGEN_DONT_PARALLELIZE
#define EIGEN_DONT_PARALLELIZE
#endif
#include <Eigen/Dense>

#include <cmath>
#include <cstdint>
#include <deque>
#include <limits>
#include <vector>

namespace atls::user {

/**
 * @brief Linear mean reversion on a pair whose Johansen weights are refitted every period (Chan, Example 5.1, as
 *   `AUDCAD_unequal.m` times it): `johansen-rolling.atls`'s `extern indicator johansen_units`.
 *
 * At period `t`, the weights `w` are the first Johansen eigenvector (a constant and one lagged difference, as
 * statsmodels' `coint_johansen(x, 0, 1)`) of periods `[t - train, t)`; the units are minus the z-score of today's
 * portfolio value over periods `[t - lookback + 1, t]`, every value taken at `w` (sample deviation), times each
 * weight. Zero units when those values are all exactly equal, or their deviation is zero.
 *
 * Eigen's decompositions are called as the C++ replication's `statistics::johansen` calls them, so the weights
 * are the same numbers; floating-point contraction is left at the compiler's default, as there.
 */
class johansen_units {
public:
  /**
   * @brief An empty window.
   * @param train The periods each fit uses, at least `lookback` and 4.
   * @param lookback The periods of the z-score, at least 2.
   */
  johansen_units(std::int64_t train, std::int64_t lookback)
  : train_(static_cast<std::size_t>(train)), lookback_(static_cast<std::size_t>(lookback)) {}
  /**
   * @brief One period's prices; from the period after the first `train`, a new fit and new units.
   * @param a The first instrument's price.
   * @param b The second instrument's price.
   */
  void update(double a, double b) {
    rows_.push_back({a, b});
    if (rows_.size() > train_ + 1) {
      rows_.pop_front();
    }
    first_ = second_ = std::numeric_limits<double>::quiet_NaN();
    if (rows_.size() < train_ + 1 || lookback_ < 2 || train_ < lookback_ || train_ < 4) {
      return; // warm-up: the fit ends yesterday
    }
    const Eigen::Index columns = 2;
    Eigen::MatrixXd train(static_cast<Eigen::Index>(train_), columns);
    for (std::size_t r = 0; r < train_; ++r) {
      train.row(static_cast<Eigen::Index>(r)) = Eigen::Map<const Eigen::RowVectorXd>(rows_[r].data(), columns);
    }
    const Eigen::VectorXd weights = eigenvectors(train).col(0);
    Eigen::VectorXd values(static_cast<Eigen::Index>(lookback_));
    for (std::size_t r = 0; r < lookback_; ++r) {
      const auto& at = rows_[train_ + 1 - lookback_ + r];
      values[static_cast<Eigen::Index>(r)] = Eigen::Map<const Eigen::VectorXd>(at.data(), columns).dot(weights);
    }
    const double mean = values.mean();
    const double sd = (values.array() - mean).matrix().norm() / std::sqrt(lookback_ - 1.0);
    const bool flat = (values.array() == values[0]).all();
    const double units = !flat && sd > 0 ? -(values[values.size() - 1] - mean) / sd : 0.0;
    first_ = units * weights[0];
    second_ = units * weights[1];
  }
  /** @brief The units times the first instrument's weight; undefined in the warm-up. */
  double first() const {
    return first_;
  }
  /** @brief The units times the second instrument's weight; undefined in the warm-up. */
  double second() const {
    return second_;
  }

private:
  /**
   * @brief Johansen's eigenvectors, normalized `v' S_kk v = 1`, in descending order of their eigenvalues, the
   *   first column's first entry positive.
   * @param x Observations in rows, series in columns.
   * @return The eigenvectors in columns.
   */
  static Eigen::MatrixXd eigenvectors(const Eigen::MatrixXd& x) {
    const Eigen::Index n = x.rows();
    const Eigen::MatrixXd level = demean(x);
    const Eigen::MatrixXd dx = level.bottomRows(n - 1) - level.topRows(n - 1);
    const Eigen::MatrixXd z = demean(dx.topRows(n - 2));
    const Eigen::MatrixXd r0 = residual(demean(dx.bottomRows(n - 2)), z);
    const Eigen::MatrixXd rk = residual(demean(level.middleRows(1, n - 2)), z);
    const double t = static_cast<double>(n - 2);
    const Eigen::MatrixXd skk = rk.transpose() * rk / t;
    const Eigen::MatrixXd sk0 = rk.transpose() * r0 / t;
    const Eigen::MatrixXd s00 = r0.transpose() * r0 / t;
    const Eigen::MatrixXd sig = sk0 * s00.ldlt().solve(sk0.transpose());
    const Eigen::GeneralizedSelfAdjointEigenSolver<Eigen::MatrixXd> solver(sig, skk);
    Eigen::MatrixXd vectors = solver.eigenvectors().rowwise().reverse();
    if (vectors(0, 0) < 0) {
      vectors = -vectors;
    }
    return vectors;
  }
  /**
   * @brief Each column less its mean.
   * @param x Observations in rows.
   * @return The demeaned columns.
   */
  static Eigen::MatrixXd demean(const Eigen::MatrixXd& x) {
    return x.rowwise() - x.colwise().mean();
  }
  /**
   * @brief The least-squares residual of each column of y on z.
   * @param y The regressands, in columns.
   * @param z The regressors, in columns.
   * @return The residuals.
   */
  static Eigen::MatrixXd residual(const Eigen::MatrixXd& y, const Eigen::MatrixXd& z) {
    return y - z * z.colPivHouseholderQr().solve(y);
  }

  /** @brief The periods each fit uses. */
  std::size_t train_;
  /** @brief The periods of the z-score. */
  std::size_t lookback_;
  /** @brief The last `train_ + 1` periods' prices, oldest first. */
  std::deque<std::vector<double>> rows_;
  /** @brief The units times the first weight. */
  double first_{std::numeric_limits<double>::quiet_NaN()};
  /** @brief The units times the second weight. */
  double second_{std::numeric_limits<double>::quiet_NaN()};
};

} // namespace atls::user
