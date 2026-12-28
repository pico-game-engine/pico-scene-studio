#pragma once
#include "asset_document.hpp"
#include <QJsonArray>

namespace author {
struct Parameter {
    QString key, label;
    double initial, minimum, maximum;
    int decimals = 0;
    QStringList choices;
    bool material = false;
    int since = 1;
    int ticksPerUnit() const {
        int ticks=1;
        for(int i=0;i<decimals;++i) ticks*=10;
        return ticks;
    }
};
inline const Parameter recipeSeed{"seed","Seed",42,0,999999};
inline const Parameter variationCount{"count","Variations",6,1,24};
inline const Parameter variationSeed{"batchSeed","Batch seed",42,0,999999};
struct Generator {
    QString name;
    QVector<Parameter> fields;
    QString category, tags;
    Mesh (*build)(const QJsonObject &);
    QJsonObject defaults(int seed = 42) const;
};
const QVector<Generator> &generators();
const Generator *generatorFor(const QJsonObject &recipe);
QJsonObject editableRecipe(const QJsonObject &recipe);
const QStringList &variationModes();
const QStringList &generatorStyles();
QJsonArray styleColors(int style);
QJsonObject styledRecipe(QJsonObject recipe, int style, QJsonArray custom = {});
const QVector<Parameter> &componentFields();
QStringList componentSources();
QJsonObject graphEdit(const QJsonObject &recipe, const QJsonObject &command);
QVector<Parameter> exposedFields(const QJsonObject &recipe);
double fieldValue(const QJsonObject &recipe, const QString &key);
void setField(QJsonObject &recipe, const QString &key, double value);
QStringList generatorFavorites();
QString favoriteGenerator(const QString &kind, bool on, bool preview);
QVector<QJsonObject> variations(const QJsonObject &recipe, QString mode, int count, int batchSeed);
QVariantMap generatorPresets();
QString saveGeneratorPreset(QString name, const QJsonObject &recipe, bool replace, bool preview);
QJsonObject pickGenerator(QWidget *parent,Library library);
QStringList detailProfiles();
QJsonObject fitDetail(QJsonObject recipe, const QString &profile);
QJsonObject budget(const Document &doc, const QString &profile);
bool canWalk(const QJsonObject &recipe);
void walkCycle(Document &doc);
void generatedBoard(Document &doc,bool walking,int views=8,int size=16);
QJsonObject lastRecipe();
void rememberRecipe(const QJsonObject &recipe);
Document generate(const QJsonObject &recipe);
} // namespace author
