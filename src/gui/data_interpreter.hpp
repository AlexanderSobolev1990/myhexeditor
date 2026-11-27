//----------------------------------------------------------------------------------------------------------------------
/// \file data_interpreter.hpp
/// \brief Таблица интерпретации байтов под курсором с выбором знака и порядка байтов

#pragma once

#include "analysis/analysis.hpp"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QTableWidget;

namespace MyHexEditor
{
namespace Gui
{

class DataInterpreter final : public QWidget
{
public:
    explicit DataInterpreter(bool russian, QWidget *parent = nullptr);
    void setData(const Bytes &bytes);
    void setError(const QString &message);

private:
    void refresh();
    QString text(const char *ru, const char *en) const;
    QTableWidget *table_ = nullptr;
    QComboBox *endian_ = nullptr;
    QCheckBox *unsigned_ = nullptr;
    Bytes bytes_;
    bool russian_;
};

} // namespace Gui
} // namespace MyHexEditor
